#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "KiCad/Environment.hpp"
#include "KiCad/Schematic.hpp"

namespace kicad {

    Result<std::shared_ptr<const Schematic>> SchematicCache::get(const std::filesystem::path& path, const std::string& projectName) {
        std::error_code ec;
        auto key = std::filesystem::absolute(path, ec).lexically_normal();
        if (ec) {
            key = path.lexically_normal();
        }
        if (const auto found = _schematics.find(key); found != _schematics.end()) {
            return found->second;
        }
        ReadOptions options;
        options.projectName = projectName;
        auto read = Schematic::read(key, options).transform([](ReadResult<Schematic>&& result) {
            return std::shared_ptr<const Schematic>(std::make_shared<Schematic>(std::move(result.value)));
        });
        return _schematics.emplace(std::move(key), std::move(read)).first->second;
    }

    namespace {

        std::filesystem::path normalPath(const std::filesystem::path& path) {
            std::error_code ec;
            auto absolute = std::filesystem::absolute(path, ec);
            return (ec ? path : absolute).lexically_normal();
        }

        /// What stays the same down the whole hierarchy.
        struct Walk {
            Environment environment;  ///< With environment variables expanded and KIPRJMOD set.
            std::optional<std::filesystem::path> projectDirectory;
            std::string projectName;
            std::shared_ptr<SchematicCache> cache;
        };

        /// The page of the use of `sheet` under `parentPath`, preferring the
        /// walk's project.  Converted legacy paths end in the sheet's own UUID.
        std::optional<std::string> pageOf(const schematic::SheetItem& sheet, const std::string& parentPath, const std::string& path, const std::string& projectName) {
            std::optional<std::string> fallback;
            for (const auto& project : sheet.instances) {
                for (const auto& entry : project.paths) {
                    if (entry.path != parentPath && entry.path != path) {
                        continue;
                    }
                    if (project.name == projectName) {
                        return entry.page;
                    }
                    if (!fallback) {
                        fallback = entry.page;
                    }
                }
            }
            return fallback;
        }

        std::vector<Result<SchematicTree>> sheetsOf(const Walk& walk, const Schematic& document, const std::string& documentPath,
                                                     const std::optional<std::filesystem::path>& directory,
                                                     std::set<std::filesystem::path>& open) {
            std::vector<Result<SchematicTree>> children;
            for (const auto& item : document.items()) {
                const auto* sheet = std::get_if<schematic::SheetItem>(&item);
                if (!sheet) {
                    continue;
                }
                children.push_back([&]() -> Result<SchematicTree> {
                    const auto name = sheet->sheetName().value_or("");
                    if (!sheet->uuid) {
                        return std::unexpected(Error{ErrorCode::MissingRequiredField, "sheet \"" + name + "\" has no UUID"});
                    }
                    SchematicTree node;
                    node.path = (documentPath == "/" ? "" : documentPath) + "/" + sheet->uuid->str();
                    node.sheetId = sheet->uuid;
                    node.page = pageOf(*sheet, documentPath, node.path, walk.projectName);
                    node.name = sheet->sheetName();
                    node.file = sheet->sheetFile();
                    if (!node.file || node.file->empty()) {
                        return std::unexpected(Error{ErrorCode::MissingRequiredField, "sheet \"" + name + "\" names no file"});
                    }
                    std::filesystem::path file = document.expandTextVariables(*node.file, walk.environment);
                    if (file.is_relative()) {
                        if (!directory) {
                            return std::unexpected(Error{ErrorCode::InvalidArgument,
                                                         "sheet \"" + name + "\": no project path to find \"" + file.string() + "\" from"});
                        }
                        file = *directory / file;
                    }
                    file = normalPath(file);
                    node.filePath = file;
                    if (open.contains(file)) {
                        return std::unexpected(Error{ErrorCode::InvalidValue, "sheet \"" + name + "\": \"" + file.string() + "\" includes itself"});
                    }
                    auto read = walk.cache ? walk.cache->get(file, walk.projectName) : SchematicCache().get(file, walk.projectName);
                    if (!read) {
                        return std::unexpected(read.error());
                    }
                    node.schematic = std::move(*read);
                    open.insert(file);
                    node.children = sheetsOf(walk, *node.schematic, node.path, file.parent_path(), open);
                    open.erase(file);
                    return node;
                }());
            }
            return children;
        }

    }  // namespace

    SchematicTree Schematic::hierarchy(const Environment& environment) const {
        Walk walk{environment, std::nullopt, {}, environment.schematicCache};
        walk.environment.expandEnvironmentVariables = true;
        std::set<std::filesystem::path> open;
        if (environment.projectPath) {
            walk.projectDirectory = normalPath(environment.projectPath->parent_path());
            walk.projectName = environment.projectPath->stem().string();
            if (!(environment.useProcessEnvironment && std::getenv("KIPRJMOD"))) {
                walk.environment.environmentVariables.try_emplace("KIPRJMOD", walk.projectDirectory->string());
            }
            // The root schematic, so that a sheet naming it is caught.
            open.insert(*walk.projectDirectory / (walk.projectName + ".kicad_sch"));
        }

        SchematicTree root;
        root.path = rootSheetId() ? "/" + rootSheetId()->str() : "/";
        root.sheetId = rootSheetId();
        for (const auto& entry : sheetInstances()) {
            if (entry.path == "/" || entry.path == root.path) {
                root.page = entry.page;
                break;
            }
        }
        root.children = sheetsOf(walk, *this, root.path, walk.projectDirectory, open);
        return root;
    }

}  // namespace kicad
