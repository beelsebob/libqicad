/// @file
/// The sheets of a schematic, and the uses of each.
#include <algorithm>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/ProjectSheets.hpp"
#include "Detail/Substitutes.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/SheetItem.hpp"

namespace qicad {

    namespace {

        std::filesystem::path normalPath(const std::filesystem::path& path) {
            std::error_code ec;
            auto absolute = std::filesystem::absolute(path, ec);
            return (ec ? path : absolute).lexically_normal();
        }

    }  // namespace

    Result<std::shared_ptr<const Schematic>> SchematicCache::get(const std::filesystem::path& path, const std::string& projectName) {
        auto key = normalPath(path);
        if (const auto found = _schematics.find(key); found != _schematics.end()) {
            return found->second.schematic;
        }
        auto stamp = detail::ContentStamp::of(key, _substitutes);
        ReadOptions options;
        options.projectName = projectName;
        auto read = detail::readSubstituted<Schematic>(key, _substitutes, options).transform([](ReadResult<Schematic>&& result) {
            return std::shared_ptr<const Schematic>(std::make_shared<Schematic>(std::move(result.value)));
        });
        return _schematics.emplace(std::move(key), Entry{std::move(read), std::move(stamp)}).first->second.schematic;
    }

    void SchematicCache::set(const std::filesystem::path& path, std::shared_ptr<const Schematic> schematic) {
        auto key = normalPath(path);
        if (const auto found = _schematics.find(key); found != _schematics.end()) {
            found->second.schematic = std::move(schematic);
            return;
        }
        auto stamp = detail::ContentStamp::of(key, _substitutes);
        _schematics.emplace(std::move(key), Entry{std::move(schematic), std::move(stamp)});
    }

    std::shared_ptr<SchematicCache> SchematicCache::emptyLike(const std::shared_ptr<SchematicCache>& cache) {
        auto out = std::make_shared<SchematicCache>();
        if (cache) {
            out->_substitutes = cache->_substitutes;
        }
        return out;
    }

    namespace {

        /// What stays the same down the whole hierarchy.
        struct Walk {
            Environment environment;  ///< With environment variables expanded and KIPRJMOD set.
            std::optional<std::filesystem::path> projectDirectory;
            std::string projectName;
            std::shared_ptr<SchematicCache> cache;
            /// The root's `sheet_instances`, where an older file has the pages of
            /// the sheets in the files below it.
            const std::vector<schematic::SheetInstance>* rootRecords = nullptr;
        };

        /// The page of the use of `sheet` under `parentPath`, preferring the
        /// walk's project; else the page the root has for it.  Converted legacy
        /// paths end in the sheet's own UUID.
        std::optional<std::string> pageOf(const Walk& walk, const schematic::SheetItem& sheet, const std::string& parentPath, const std::string& path) {
            std::optional<std::string> fallback;
            for (const auto& project : sheet.instances) {
                for (const auto& entry : project.paths) {
                    if (entry.path != parentPath && entry.path != path) {
                        continue;
                    }
                    if (project.name == walk.projectName) {
                        return entry.page;
                    }
                    if (!fallback) {
                        fallback = entry.page;
                    }
                }
            }
            if (!fallback) {
                if (const auto record = std::ranges::find(*walk.rootRecords, path, &schematic::SheetInstance::path); record != walk.rootRecords->end()) {
                    return record->page;
                }
            }
            return fallback;
        }

        /// A sheet waiting to be visited, with the files of the sheets above it.
        struct Pending {
            std::optional<std::string> parentPath;
            Result<SchematicSheet> sheet;
            std::set<std::filesystem::path> open;
        };

        /// The sheet `sheet` places in `document` (at `documentPath`, in
        /// `directory`), read, or why it cannot be.
        Result<SchematicSheet> sheetOf(const Walk& walk, const schematic::SheetItem& sheet, const Schematic& document, const std::string& documentPath,
                                       const std::optional<std::filesystem::path>& directory, const std::set<std::filesystem::path>& open) {
            const auto name = sheet.sheetName().value_or("");
            if (!sheet.uuid()) {
                return std::unexpected(Error{ErrorCode::MissingRequiredField, "sheet \"" + name + "\" has no UUID"});
            }
            SchematicSheet node;
            node.parentPath = documentPath;
            node.path = (documentPath == "/" ? "" : documentPath) + "/" + sheet.uuid()->str();
            node.sheetId = sheet.uuid();
            node.page = pageOf(walk, sheet, documentPath, node.path);
            node.name = sheet.sheetName();
            node.file = sheet.sheetFile();
            if (!node.file || node.file->empty()) {
                return std::unexpected(Error{ErrorCode::MissingRequiredField, "sheet \"" + name + "\" names no file"});
            }
            std::filesystem::path file = document.expandTextVariables(*node.file, walk.environment);
            if (file.is_relative()) {
                if (!directory) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, "sheet \"" + name + "\": no project path to find \"" + file.string() + "\" from"});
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
            return node;
        }

    }  // namespace

    void Schematic::forEachSheet(const Environment& environment, const std::function<void(const Schematic& document, const SchematicSheet& sheet)>& visit,
                                 const std::function<void(const std::string& parentPath, const Error& error)>& onError, SheetOrder order) const {
        Walk walk{environment, std::nullopt, {}, environment.schematicCache, &sheetInstances()};
        walk.environment.expandEnvironmentVariables = true;
        std::set<std::filesystem::path> open;
        if (environment.projectPath) {
            walk.projectDirectory = normalPath(environment.projectPath->parent_path());
            walk.projectName = environment.projectPath->stem().string();
            // The project's directory, not the process environment's KIPRJMOD.
            walk.environment.environmentVariables.try_emplace("KIPRJMOD", walk.projectDirectory->string());
        }
        // Where the root's sheets' files are found from, and its own file, so that a
        // sheet naming it is caught.
        std::optional<std::filesystem::path> rootDirectory = walk.projectDirectory;
        if (const auto file = detail::topLevelFile(*this, environment)) {
            rootDirectory = file->parent_path();
            open.insert(*file);
        } else if (walk.projectDirectory) {
            open.insert(*walk.projectDirectory / (walk.projectName + ".kicad_sch"));
        }

        SchematicSheet root;
        root.sheetId = detail::leadingUuid(*this, environment);
        root.path = root.sheetId ? "/" + root.sheetId->str() : "/";
        for (const auto& entry : sheetInstances()) {
            if (detail::isOwnRecord(entry, *this, root.path)) {
                root.page = entry.page;
                break;
            }
        }

        // Depth first takes from the back, pushing each sheet's children in
        // reverse; breadth first takes from the front.
        std::deque<Pending> pending;
        pending.push_back(Pending{std::nullopt, std::move(root), std::move(open)});
        while (!pending.empty()) {
            Pending next = order == SheetOrder::DepthFirst ? std::move(pending.back()) : std::move(pending.front());
            order == SheetOrder::DepthFirst ? pending.pop_back() : pending.pop_front();
            if (!next.sheet) {
                onError(*next.parentPath, next.sheet.error());
                continue;
            }
            const SchematicSheet& sheet = *next.sheet;
            const Schematic& document = sheet.schematic ? *sheet.schematic : *this;
            visit(document, sheet);
            const auto directory = sheet.filePath ? std::optional(sheet.filePath->parent_path()) : rootDirectory;
            if (sheet.filePath) {
                next.open.insert(*sheet.filePath);
            }
            std::vector<Pending> children;
            for (const auto& item : document.items()) {
                if (const auto* placed = qicad::getIf<schematic::SheetItem>(&item)) {
                    children.push_back(Pending{sheet.path, sheetOf(walk, *placed, document, sheet.path, directory, next.open), next.open});
                }
            }
            if (order == SheetOrder::DepthFirst) {
                std::move(children.rbegin(), children.rend(), std::back_inserter(pending));
            } else {
                std::move(children.begin(), children.end(), std::back_inserter(pending));
            }
        }
    }

    void Schematic::forEachSheet(const Environment& environment, const std::function<void(const Schematic& document, const SchematicSheet& sheet)>& visit,
                                 SheetOrder order) const {
        forEachSheet(environment, visit, [](const std::string&, const Error&) {}, order);
    }

    SchematicTree Schematic::hierarchy(const Environment& environment) const {
        SchematicTree root;
        // Depth first, a sheet's parent is the latest node visited at its path,
        // and nodes are only added under the sheets still being walked, so
        // these pointers stay valid while they are needed.
        std::map<std::string, SchematicTree*> nodes;
        const auto treeOf = [](const SchematicSheet& sheet) {
            return SchematicTree{sheet.path, sheet.sheetId, sheet.page, sheet.name, sheet.file, sheet.filePath, sheet.schematic, {}};
        };
        forEachSheet(
            environment,
            [&](const Schematic&, const SchematicSheet& sheet) {
                if (!sheet.parentPath) {
                    root = treeOf(sheet);
                    nodes[root.path] = &root;
                    return;
                }
                auto& children = nodes.at(*sheet.parentPath)->children;
                children.push_back(treeOf(sheet));
                nodes[sheet.path] = &*children.back();
            },
            [&](const std::string& parentPath, const Error& error) { nodes.at(parentPath)->children.push_back(std::unexpected(error)); });
        return root;
    }

}  // namespace qicad
