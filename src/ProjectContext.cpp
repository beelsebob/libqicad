/// @file
/// Finding and reading a project's files: see ProjectContext.hpp.
#include "QiCad/ProjectContext.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <string_view>
#include <system_error>
#include <utility>

#include "Detail/Files.hpp"
#include "Detail/Paths.hpp"
#include "Detail/ProjectSheets.hpp"
#include "Detail/Substitutes.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/LibraryManager.hpp"
#include "QiCad/LibraryPaths.hpp"
#include "QiCad/LibraryTable.hpp"
#include "QiCad/LibraryTable/Kind.hpp"
#include "QiCad/LibraryTable/Resolution.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/SymbolLibraries.hpp"

namespace qicad {

    namespace fs = std::filesystem;

    detail::FileStamp detail::FileStamp::of(const fs::path& path) {
        FileStamp out;
        std::error_code error;
        const auto status = fs::status(path, error);
        out.found = status.type() != fs::file_type::not_found;
        if (!out.found) {
            return out;
        }
        if (const auto modified = fs::last_write_time(path, error); !error) {
            out.modified = modified;
        }
        if (status.type() == fs::file_type::regular) {
            if (const auto size = fs::file_size(path, error); !error) {
                out.size = size;
            }
        }
        return out;
    }

    namespace {

        using Kind = ProjectContext::File::Kind;

        fs::path normalPath(const fs::path& path) {
            std::error_code error;
            const auto absolute = fs::absolute(path, error);
            return (error ? path : absolute).lexically_normal();
        }

        /// `path`, absolute and normal, without symbolic links as far as it exists.
        fs::path canonicalPath(const fs::path& path) {
            std::error_code error;
            auto canonical = fs::weakly_canonical(path, error);
            return error ? path : canonical;
        }

        fs::path namesake(fs::path path, std::string_view extension) {
            return path.replace_extension(extension);
        }

        /// `error`, about `path`, naming it.
        Error naming(const fs::path& path, Error error) {
            if (error.message.find(path.string()) == std::string::npos) {
                error.message = detail::quoted(path) + ": " + error.message;
            }
            return error;
        }

        /// A top-level sheet a project lists.
        struct ListedSheet {
            std::string name;
            fs::path path;
        };

        /// The top-level sheets with files that `project`, read from `path`, lists.
        std::vector<ListedSheet> listedSheets(const Project& project, const fs::path& path) {
            std::vector<ListedSheet> out;
            const auto& settings = project.schematicSettings();
            if (!settings || !settings->topLevelSheets) {
                return out;
            }
            Environment environment;
            environment.project = &project;
            environment.projectPath = path;
            for (const auto& sheet : *settings->topLevelSheets) {
                if (sheet.filename && !sheet.filename->empty()) {
                    out.push_back({sheet.name.value_or(""), environment.resolvePath(*sheet.filename)});
                }
            }
            return out;
        }

        /// The project beside the schematic at `path` that lists it as a
        /// top-level sheet, if one does.  Those that cannot be read are passed
        /// over, unless read from substitutes: they are not known to have to do
        /// with it.
        Result<std::optional<fs::path>> projectListing(const fs::path& path, const std::vector<detail::Substitute>& substitutes, const ReadOptions& options) {
            const fs::path directory = path.has_parent_path() ? path.parent_path() : fs::path(".");
            std::vector<fs::path> projects;
            std::error_code error;
            for (fs::directory_iterator entry(directory, error), end; !error && entry != end; entry.increment(error)) {
                if (entry->path().extension() == ".kicad_pro") {
                    projects.push_back(entry->path());
                }
            }
            // Those there only as substitutes.
            const fs::path canonicalDirectory = canonicalPath(normalPath(path)).parent_path();
            for (const detail::Substitute& substitute : substitutes) {
                if (substitute.source.extension() == ".kicad_pro" && substitute.canonical.parent_path() == canonicalDirectory &&
                    !detail::FileStamp::of(substitute.source).found) {
                    projects.push_back(directory / substitute.source.filename());
                }
            }
            std::vector<fs::path> listing;
            for (const fs::path& project : projects) {
                const auto read = detail::readSubstituted<Project>(project, substitutes, options);
                if (!read) {
                    if (detail::Substitute::find(substitutes, project)) {
                        return std::unexpected(read.error());
                    }
                    continue;
                }
                if (std::ranges::any_of(listedSheets(read->value, project), [&path](const ListedSheet& sheet) { return detail::sameFile(sheet.path, path); })) {
                    listing.push_back(project);
                }
            }
            if (listing.size() > 1) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, detail::quoted(path) + ": " + std::to_string(listing.size()) +
                                                                             " projects beside it have it as a top-level sheet, so which to open must be named"});
            }
            return listing.empty() ? std::nullopt : std::optional(std::move(listing.front()));
        }

    }  // namespace

    const detail::Substitute* detail::Substitute::find(const std::vector<Substitute>& substitutes, const fs::path& source) {
        if (substitutes.empty()) {
            return nullptr;
        }
        const fs::path canonical = canonicalPath(normalPath(source));
        const auto found =
            std::ranges::find_if(substitutes, [&](const Substitute& each) { return each.canonical == canonical || sameFile(each.source, source); });
        return found == substitutes.end() ? nullptr : &*found;
    }

    detail::ContentStamp detail::ContentStamp::of(const fs::path& path, const std::vector<Substitute>& substitutes) {
        ContentStamp out{FileStamp::of(path)};
        if (const Substitute* substitute = Substitute::find(substitutes, path)) {
            out.substitute = substitute->file;
            if (!substitute->contents) {
                out.substituteStamp = FileStamp::of(substitute->file);
            }
        }
        return out;
    }

    bool detail::ContentStamp::changed(const fs::path& path) const {
        return FileStamp::of(path) != source || (substituteStamp && FileStamp::of(*substitute) != *substituteStamp);
    }

    ProjectContext::ProjectContext() = default;
    ProjectContext::ProjectContext(ProjectContext&&) noexcept = default;
    ProjectContext& ProjectContext::operator=(ProjectContext&&) noexcept = default;
    ProjectContext::~ProjectContext() = default;

    bool ProjectContext::lookFor(File::Kind kind, const fs::path& path) {
        const fs::path key = normalPath(path);
        if (const auto known = std::ranges::find(_files, key, [](const Tracked& each) -> const fs::path& { return each.file.path; }); known != _files.end()) {
            return known->stamp.found();
        }
        auto stamp = detail::ContentStamp::of(key, _substitutes);
        const bool found = stamp.found();
        _files.push_back({{kind, key, stamp.source.found, stamp.substitute}, std::move(stamp)});
        return found;
    }

    Result<void> ProjectContext::setSubstitutes(const std::map<fs::path, FileSubstitute>& given) {
        constexpr std::array<std::string_view, 4> kinds = {".kicad_pro", ".kicad_pcb", ".kicad_dru", ".kicad_sch"};
        for (const auto& [from, to] : given) {
            const fs::path source = normalPath(from);
            const fs::path file = normalPath(to.path);
            if (std::ranges::find(kinds, source.extension().string()) == kinds.end()) {
                warnings.push_back({source, Error{ErrorCode::InvalidArgument, "its substitute " + detail::quoted(file) +
                                                                                  " is not used: only projects, boards, custom rules and schematics can have one"}});
                continue;
            }
            // Now, as a sheet is read only when it is wanted, where not
            // everything that reads it says that it could not be.
            std::error_code error;
            if (!to.contents && (!fs::is_regular_file(file, error) || !std::ifstream(file, std::ios::binary))) {
                return std::unexpected(
                    Error{ErrorCode::IoError, detail::quoted(source) + ": its substitute " + detail::quoted(file) + " is not a readable regular file"});
            }
            if (const auto* other = detail::Substitute::find(_substitutes, source)) {
                if (!detail::sameFile(other->file, file) || other->contents != to.contents) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, detail::quoted(source) + ": has two substitutes, " + detail::quoted(other->file) +
                                                                                 " and " + detail::quoted(file)});
                }
                continue;
            }
            _substitutes.push_back({source, canonicalPath(source), file, to.contents});
        }
        environment.schematicCache->_substitutes = _substitutes;
        return {};
    }

    void ProjectContext::warn(const fs::path& file, std::vector<Error> errors) {
        for (Error& error : errors) {
            warnings.push_back({file, std::move(error)});
        }
    }

    Result<ProjectContext> ProjectContext::open(const fs::path& path, const ProjectContextOptions& options) {
        const fs::path extension = path.extension();
        const bool isProject = extension == ".kicad_pro";
        const bool isBoard = extension == ".kicad_pcb";
        const bool isSchematic = extension == ".kicad_sch";
        if (!isProject && !isBoard && !isSchematic) {
            return std::unexpected(Error{ErrorCode::InvalidFileName,
                                         detail::quoted(path) + ": file name must end in \".kicad_pro\", \".kicad_pcb\" or \".kicad_sch\""});
        }
        ProjectContext out;
        if (auto done = out.setSubstitutes(options.substitutes); !done) {
            return std::unexpected(std::move(done.error()));
        }

        /// Reads the file at `from` into `to` if it is there, or fails without
        /// one if it is `required`.
        const auto read = [&]<class Document>(Kind kind, const fs::path& from, bool required, std::unique_ptr<Document>& to) -> Result<void> {
            if (!out.lookFor(kind, from) && !required) {
                return {};
            }
            auto result = detail::readSubstituted<Document>(from, out._substitutes, options.read);
            if (!result) {
                return std::unexpected(naming(from, std::move(result.error())));
            }
            out.warn(from, std::move(result->diagnostics));
            to = std::make_unique<Document>(std::move(result->value));
            return {};
        };

        // The file given, first: whatever else is wrong, it is what was asked for.
        if (!out.lookFor(isProject ? Kind::Project : isBoard ? Kind::Board : Kind::Schematic, path)) {
            return std::unexpected(detail::readFile(path).error());
        }
        if (isBoard && options.board) {
            if (auto done = read(Kind::Board, path, true, out.board); !done) {
                return std::unexpected(std::move(done.error()));
            }
        }

        fs::path projectPath = options.project.value_or(namesake(path, ".kicad_pro"));
        bool projectRequired = isProject || options.project;
        if (isProject && options.project && !detail::sameFile(*options.project, path)) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, detail::quoted(path) + ": another project is named, " + detail::quoted(*options.project)});
        }
        if (!out.lookFor(Kind::Project, projectPath) && !projectRequired && isSchematic) {
            auto listing = projectListing(path, out._substitutes, options.read);
            if (!listing) {
                return std::unexpected(std::move(listing.error()));
            }
            if (*listing) {
                projectPath = std::move(**listing);
                projectRequired = true;
            }
        }
        if (auto done = read(Kind::Project, projectPath, projectRequired, out.project); !done) {
            return std::unexpected(std::move(done.error()));
        }

        const fs::path boardPath = isBoard ? path : namesake(projectPath, ".kicad_pcb");
        if (!isBoard && options.board) {
            if (auto done = read(Kind::Board, boardPath, false, out.board); !done) {
                return std::unexpected(std::move(done.error()));
            }
        }
        if (auto done = read(Kind::CustomRules, options.rules.value_or(namesake(boardPath, ".kicad_dru")), options.rules.has_value(), out.rules); !done) {
            return std::unexpected(std::move(done.error()));
        }

        out.environment.project = out.project.get();
        out.environment.projectPath = projectPath;
        out.environment.boardPath = boardPath;
        out.environment.variant = options.variant;
        libraryPaths::VariableOptions variables;
        variables.overrides = options.environmentVariables;
        std::vector<Error> problems;
        out.environment.environmentVariables = libraryPaths::pathVariables(variables, &problems);
        out.warn(variables.settingsDirectory ? *variables.settingsDirectory / "kicad_common.json" : fs::path(), std::move(problems));

        if (options.schematics) {
            if (auto done = out.readSchematics(path, options); !done) {
                return std::unexpected(std::move(done.error()));
            }
        }
        if (options.libraries) {
            if (auto done = out.openLibraries(options, variables.settingsDirectory); !done) {
                return std::unexpected(std::move(done.error()));
            }
        }
        return out;
    }

    Result<void> ProjectContext::readSchematics(const fs::path& opened, const ProjectContextOptions& options) {
        const fs::path& projectPath = *environment.projectPath;
        std::vector<ListedSheet> sheets;
        if (project) {
            sheets = listedSheets(*project, projectPath);
        }
        const bool listed = !sheets.empty();
        if (!listed) {
            sheets.push_back({{}, namesake(projectPath, ".kicad_sch")});
        }
        const bool isSchematic = opened.extension() == ".kicad_sch";
        if (isSchematic) {
            const auto found = std::ranges::find_if(sheets, [&](const ListedSheet& sheet) { return detail::sameFile(sheet.path, opened); });
            if (found == sheets.end()) {
                sheets.push_back({{}, opened});
            } else {
                found->path = opened;  // As the caller spells it.
            }
        }

        ReadOptions reading = options.read;
        if (reading.projectName.empty()) {
            reading.projectName = projectPath.stem().string();
        }
        for (ListedSheet& sheet : sheets) {
            if (std::ranges::any_of(schematics, [&](const TopLevelSchematic& other) { return detail::sameFile(other.path, sheet.path); })) {
                continue;  // Listed twice.
            }
            if (!lookFor(Kind::Schematic, sheet.path)) {
                if (listed) {
                    warnings.push_back({sheet.path, Error{ErrorCode::IoError, "the project has it as a top-level sheet, but it is not there"}});
                }
                continue;
            }
            auto read = detail::readSubstituted<Schematic>(sheet.path, _substitutes, reading);
            if (!read) {
                return std::unexpected(naming(sheet.path, std::move(read.error())));
            }
            warn(sheet.path, std::move(read->diagnostics));
            auto document = std::make_shared<const Schematic>(std::move(read->value));
            environment.schematicCache->set(sheet.path, document);
            schematics.push_back({sheet.name.empty() ? sheet.path.stem().string() : std::move(sheet.name), std::move(sheet.path), std::move(document)});
        }
        return {};
    }

    Result<void> ProjectContext::openLibraries(const ProjectContextOptions& options, const std::optional<fs::path>& settingsDirectory) {
        const fs::path directory = normalPath(*environment.projectPath).parent_path();
        // KIPRJMOD is the project's directory, whatever the process
        // environment says; the project's text variables come before both.
        libraryTable::ResolveOptions resolving;
        resolving.validation = Validation::Lenient;
        resolving.variables = environment.environmentVariables;
        resolving.variables["KIPRJMOD"] = directory.generic_string();
        if (project && project->textVariables()) {
            for (const auto& [name, value] : *project->textVariables()) {
                resolving.variables[name] = value;
            }
        }
        for (const auto& [name, value] : options.environmentVariables) {
            resolving.variables[name] = value;
        }
        resolving.useEnvironment = true;
        resolving.fallbackName = libraryPaths::historicalAlias;

        const auto open = [&]<class Libraries>(libraryTable::Kind kind, std::shared_ptr<const Libraries>& to) -> Result<void> {
            const std::string name(libraryTable::fileName(kind));
            std::optional<fs::path> global;
            if (settingsDirectory && lookFor(Kind::LibraryTable, *settingsDirectory / name)) {
                global = *settingsDirectory / name;
            }
            std::optional<fs::path> own;
            if (lookFor(Kind::LibraryTable, directory / name)) {
                own = directory / name;
            }
            // Resolving passes over a table it cannot read, with a warning,
            // which is for those that others include.
            for (const auto& table : {global, own}) {
                if (!table) {
                    continue;
                }
                if (auto read = LibraryTable::read(*table, kind, ReadOptions{.validation = Validation::Lenient}); !read) {
                    return std::unexpected(naming(*table, std::move(read.error())));
                }
            }
            auto opened = Libraries::open(global, own, resolving);
            if (!opened) {
                return std::unexpected(naming(own ? *own : global.value_or(directory / name), std::move(opened.error())));
            }
            warn(own ? *own : global.value_or(directory / name), std::move(opened->diagnostics));
            to = std::move(opened->value);
            // The tables those include.
            for (const auto& library : to->libraries().libraries) {
                lookFor(Kind::LibraryTable, library.table);
            }
            return {};
        };
        if (auto done = open(libraryTable::Kind::Symbol, environment.symbolLibraries); !done) {
            return done;
        }
        if (auto done = open(libraryTable::Kind::Footprint, environment.footprintLibraries); !done) {
            return done;
        }
        environment.installedLibraries = std::make_shared<const LibraryManager>();
        return {};
    }

    Environment ProjectContext::boardEnvironment(const Board& shown) const {
        Environment out = environment;
        out.board = &shown;
        return out;
    }

    Environment ProjectContext::boardEnvironment() const {
        Environment out = environment;
        out.board = board.get();
        return out;
    }

    Environment ProjectContext::schematicEnvironment(std::size_t index) const {
        Environment out = environment;
        if (index < schematics.size()) {
            out.schematic = schematics[index].schematic.get();
            out.schematicPath = schematics[index].path;
        }
        return out;
    }

    // --- changes on disk -------------------------------------------------------------------

    std::vector<ProjectContext::Tracked> ProjectContext::tracked() const {
        std::vector<Tracked> out = _files;
        if (environment.schematicCache) {
            for (const auto& [path, entry] : environment.schematicCache->_schematics) {
                if (std::ranges::none_of(_files, [&](const Tracked& each) { return each.file.path == path; })) {
                    out.push_back({{Kind::Schematic, path, entry.stamp.source.found, entry.stamp.substitute}, entry.stamp});
                }
            }
        }
        return out;
    }

    std::vector<ProjectContext::File> ProjectContext::files() const {
        std::vector<File> out;
        for (Tracked& each : tracked()) {
            out.push_back(std::move(each.file));
        }
        return out;
    }

    std::vector<fs::path> ProjectContext::changedFiles() const {
        std::vector<fs::path> out;
        for (Tracked& each : tracked()) {
            if (each.stamp.changed(each.file.path)) {
                out.push_back(std::move(each.file.path));
            }
        }
        return out;
    }

    void ProjectContext::markCurrent(const fs::path& path) {
        const fs::path key = normalPath(path);
        const auto forget = [&key](std::vector<detail::Substitute>& substitutes) {
            if (const auto* substitute = detail::Substitute::find(substitutes, key)) {
                substitutes.erase(substitutes.begin() + (substitute - substitutes.data()));
            }
        };
        forget(_substitutes);
        const detail::ContentStamp stamp{detail::FileStamp::of(key)};
        for (Tracked& each : _files) {
            if (detail::sameFile(each.file.path, key)) {
                each.file.found = stamp.source.found;
                each.file.substitute.reset();
                each.stamp = stamp;
            }
        }
        if (environment.schematicCache) {
            forget(environment.schematicCache->_substitutes);
            for (auto& [cached, entry] : environment.schematicCache->_schematics) {
                if (detail::sameFile(cached, key)) {
                    entry.stamp = stamp;
                }
            }
        }
    }

    // --- calls that take a context ---------------------------------------------------------
    //
    // Each is the call that takes an Environment and the rules, with the
    // context's, showing the board it is called on.

    Result<std::vector<board::CopperShape>> Board::layerShapes(const board::Item& item, const std::string& layer, const ProjectContext& context,
                                                               std::vector<board::UndrawnItem>* undrawn) const {
        return layerShapes(item, layer, context.boardEnvironment(*this), context.rules.get(), undrawn);
    }

    Result<geo::BRep2d> Board::layerShape(const std::string& layer, const ProjectContext& context, std::vector<board::UndrawnItem>* undrawn) const {
        return layerShape(layer, context.boardEnvironment(*this), context.rules.get(), undrawn);
    }

    Result<std::vector<std::uint8_t>> Board::pdfData(const ProjectContext& context, FootprintPopupStyle footprintPopups) const {
        return pdfData(context.boardEnvironment(*this), context.rules.get(), footprintPopups);
    }

    Result<void> Board::exportPdf(const fs::path& outPath, const ProjectContext& context, FootprintPopupStyle footprintPopups) const {
        return exportPdf(outPath, context.boardEnvironment(*this), context.rules.get(), footprintPopups);
    }

    Result<std::vector<std::uint8_t>> Board::postScriptData(const ProjectContext& context) const {
        return postScriptData(context.boardEnvironment(*this), context.rules.get());
    }

    Result<void> Board::exportPostScript(const fs::path& outPath, const ProjectContext& context) const {
        return exportPostScript(outPath, context.boardEnvironment(*this), context.rules.get());
    }

    Result<std::vector<std::uint8_t>> Board::svgData(const ProjectContext& context, std::size_t page, FootprintPopupStyle footprintPopups) const {
        return svgData(context.boardEnvironment(*this), context.rules.get(), page, footprintPopups);
    }

    Result<void> Board::exportSvg(const fs::path& outPath, const ProjectContext& context, std::size_t page, FootprintPopupStyle footprintPopups) const {
        return exportSvg(outPath, context.boardEnvironment(*this), context.rules.get(), page, footprintPopups);
    }

    Result<std::vector<std::uint8_t>> Board::pngData(const ProjectContext& context, std::size_t page, double dotsPerInch) const {
        return pngData(context.boardEnvironment(*this), context.rules.get(), page, dotsPerInch);
    }

    Result<void> Board::exportPng(const fs::path& outPath, const ProjectContext& context, std::size_t page, double dotsPerInch) const {
        return exportPng(outPath, context.boardEnvironment(*this), context.rules.get(), page, dotsPerInch);
    }

    Result<std::string> Board::gerberData(const std::string& layer, const ProjectContext& context, const board::GerberOptions& options) const {
        return gerberData(layer, context.boardEnvironment(*this), context.rules.get(), options);
    }

    Result<std::vector<fs::path>> Board::exportGerbers(const fs::path& directory, const ProjectContext& context, const board::GerberOptions& options) const {
        return exportGerbers(directory, context.boardEnvironment(*this), context.rules.get(), options);
    }

    Result<void> Board::exportGerber(const fs::path& path, const ProjectContext& context, const board::GerberOptions& options) const {
        return exportGerber(path, context.boardEnvironment(*this), context.rules.get(), options);
    }

    Result<std::vector<std::uint8_t>> Board::stepData(const ProjectContext& context, const board::StepOptions& options,
                                                      std::vector<board::StepWarning>* warnings) const {
        return stepData(context.boardEnvironment(*this), context.rules.get(), options, warnings);
    }

    Result<void> Board::exportStep(const fs::path& outPath, const ProjectContext& context, const board::StepOptions& options,
                                   std::vector<board::StepWarning>* warnings) const {
        return exportStep(outPath, context.boardEnvironment(*this), context.rules.get(), options, warnings);
    }

    Result<std::vector<std::uint8_t>> Board::gltfData(const ProjectContext& context, const board::GltfOptions& options,
                                                      std::vector<board::StepWarning>* warnings) const {
        return gltfData(context.boardEnvironment(*this), context.rules.get(), options, warnings);
    }

    Result<void> Board::exportGltf(const fs::path& outPath, const ProjectContext& context, const board::GltfOptions& options,
                                   std::vector<board::StepWarning>* warnings) const {
        return exportGltf(outPath, context.boardEnvironment(*this), context.rules.get(), options, warnings);
    }

    Result<board::Scene3d> Board::scene3d(const ProjectContext& context, const board::MeshOptions& options, std::vector<board::StepWarning>* warnings) const {
        return scene3d(context.boardEnvironment(*this), context.rules.get(), options, warnings);
    }

    void Board::setStandardInputs(const ProjectContext& context, const std::set<drc::KiCadQuirk>& kicadQuirks) {
        setStandardInputs(context.boardEnvironment(*this), context.rules.get(), kicadQuirks);
    }

    drc::RuleSet Board::designRules(const ProjectContext& context) const {
        return designRules(context.boardEnvironment(*this), context.rules.get());
    }

    void Board::checkDesignRules(const ProjectContext& context, drc::Completion completion, drc::ProgressCallback progress) const {
        checkDesignRules(context.boardEnvironment(*this), context.rules.get(), std::move(completion), std::move(progress));
    }

    Result<drc::Report> Board::checkDesignRulesAndWait(const ProjectContext& context, drc::ProgressCallback progress) const {
        return checkDesignRulesAndWait(context.boardEnvironment(*this), context.rules.get(), std::move(progress));
    }

    void Board::refillZone(const board::ZoneItem& zone, const ProjectContext& context, board::ZoneFillCompletion completion, bool refillLowerPriority) const {
        refillZone(zone, context.boardEnvironment(*this), context.rules.get(), std::move(completion), refillLowerPriority);
    }

    void Board::refillZones(ZoneIterator zones, const ProjectContext& context, board::ZoneFillCompletion completion, bool refillLowerPriority) const {
        refillZones(std::move(zones), context.boardEnvironment(*this), context.rules.get(), std::move(completion), refillLowerPriority);
    }

    void Board::refillZones(const ProjectContext& context, board::ZoneFillCompletion completion) const {
        refillZones(context.boardEnvironment(*this), context.rules.get(), std::move(completion));
    }

    ClearanceResolver::ClearanceResolver(const Board& board, const ProjectContext& context)
        : ClearanceResolver(board, context.boardEnvironment(board), context.rules.get()) {}

    ClearanceResolver::ClearanceResolver(const Board& board, const ProjectContext& context, const drc::Fallbacks& fallbacks)
        : ClearanceResolver(board, context.boardEnvironment(board), fallbacks, context.rules.get()) {}

}  // namespace qicad
