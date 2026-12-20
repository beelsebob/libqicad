/// @file
/// A project's top-level sheets, the pages of all their hierarchies, and the
/// files read to be changed together.
#include "Detail/ProjectSheets.hpp"

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <system_error>
#include <utility>

#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic/SheetItem.hpp"

namespace qicad::detail {

    namespace {

        /// The project's top-level sheets, when it lists several; else null.
        const std::vector<project::TopLevelSheet>* topLevelSheets(const Environment& environment) {
            const auto* settings = environment.project && environment.project->schematicSettings() ? &*environment.project->schematicSettings() : nullptr;
            return settings && settings->topLevelSheets && settings->topLevelSheets->size() > 1 ? &*settings->topLevelSheets : nullptr;
        }

        /// The sheet symbol whose UUID is `id` in `document`, or null.
        const schematic::SheetItem* sheetItem(const Schematic& document, const Uuid& id) {
            for (const schematic::Item& item : document.items()) {
                if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&item); sheet && sheet->uuid() == id) {
                    return sheet;
                }
            }
            return nullptr;
        }

        bool isEntryOf(const project::TopLevelSheet& sheet, const Schematic& root, const Environment& environment) {
            if (environment.schematicPath) {
                const std::string file = sheet.filename.value_or("");
                if (file.empty()) {
                    return false;
                }
                return sameFile(environment.resolvePath(file), *environment.schematicPath);
            }
            return sheet.uuid && root.rootSheetId() && *sheet.uuid == *root.rootSheetId();
        }

    }  // namespace

    bool sameFile(const std::filesystem::path& a, const std::filesystem::path& b) {
        std::error_code error;
        if (std::filesystem::equivalent(a, b, error)) {
            return true;
        }
        const auto normal = [](const std::filesystem::path& path) {
            std::error_code failed;
            const auto absolute = std::filesystem::absolute(path, failed);
            return (failed ? path : absolute).lexically_normal();
        };
        return normal(a) == normal(b);
    }

    const project::TopLevelSheet* topLevelEntry(const Schematic& root, const Environment& environment) {
        const auto* listed = topLevelSheets(environment);
        if (!listed || (environment.schematic && environment.schematic != &root)) {
            return nullptr;
        }
        const auto found = std::ranges::find_if(*listed, [&](const auto& sheet) { return isEntryOf(sheet, root, environment); });
        return found == listed->end() ? nullptr : &*found;
    }

    std::optional<Uuid> leadingUuid(const Schematic& root, const Environment& environment) {
        const project::TopLevelSheet* entry = topLevelEntry(root, environment);
        const bool named = entry && entry->uuid && !entry->uuid->empty() && entry->uuid->str() != "00000000-0000-0000-0000-000000000000";
        return named ? entry->uuid : root.rootSheetId();
    }

    std::optional<std::filesystem::path> topLevelFile(const Schematic& root, const Environment& environment) {
        const project::TopLevelSheet* entry = topLevelEntry(root, environment);
        if (!entry || (!environment.schematicPath && entry->filename.value_or("").empty())) {
            return std::nullopt;
        }
        std::error_code failed;
        const std::filesystem::path path = environment.schematicPath ? *environment.schematicPath : environment.resolvePath(*entry->filename);
        const auto absolute = std::filesystem::absolute(path, failed);
        return (failed ? path : absolute).lexically_normal();
    }

    bool isOwnRecord(const schematic::SheetInstance& record, const Schematic& document, const std::string& path) {
        return record.path == "/" || record.path == path || (document.rootSheetId() && record.path == "/" + document.rootSheetId()->str());
    }

    std::vector<ProjectTree> projectTrees(const Schematic& schematic, const Environment& environment, std::vector<Error>& warnings,
                                          const std::function<void(const Error& error)>& onError) {
        ProjectTree own{&schematic, {}, std::nullopt, nullptr, environment};
        own.environment.schematic = &schematic;
        if (!own.environment.schematicCache) {
            // So that a file used twice is still one document.
            own.environment.schematicCache = std::make_shared<SchematicCache>();
        }
        const auto* listed = topLevelSheets(environment);
        const project::TopLevelSheet* entry = topLevelEntry(schematic, own.environment);
        if (!entry) {
            if (listed) {
                warnings.push_back(
                    {ErrorCode::InvalidArgument, "the project has " + std::to_string(listed->size()) +
                                                     " top-level sheets, and this schematic is not one of them: only its own hierarchy was "
                                                     "looked at, so its references and page numbers may repeat theirs"});
            }
            return {std::move(own)};
        }
        if (!environment.projectPath) {
            onError({ErrorCode::InvalidArgument, "there is no project path to find its other top-level sheets from"});
        }
        const std::string projectName = environment.projectPath ? environment.projectPath->stem().string() : std::string();
        std::vector<ProjectTree> out;
        std::vector<std::filesystem::path> taken;
        std::map<std::string, std::string> named;
        for (const project::TopLevelSheet& sheet : *listed) {
            const bool isOwn = &sheet == entry;
            const std::string file = sheet.filename.value_or("");
            if (!isOwn && !environment.projectPath) {
                continue;
            }
            if (!isOwn && file.empty()) {
                onError({ErrorCode::MissingRequiredField, "the project's top-level sheet \"" + sheet.name.value_or("") + "\" names no file"});
                continue;
            }
            const std::filesystem::path path = file.empty() ? environment.schematicPath.value_or("") : environment.resolvePath(file);
            if (!isOwn &&
                (isEntryOf(sheet, schematic, environment) || std::ranges::any_of(taken, [&path](const auto& other) { return sameFile(path, other); }))) {
                continue;  // Listed twice.
            }
            taken.push_back(path);
            ProjectTree tree = own;
            tree.name = sheet.name.value_or("");
            if (tree.name.empty()) {
                tree.name = path.empty() ? std::string("Root") : path.stem().string();
            }
            if (!isOwn) {
                auto read = own.environment.schematicCache->get(path, projectName);
                if (!read) {
                    onError(read.error());
                    continue;
                }
                tree.document = std::move(*read);
                tree.root = tree.document.get();
                tree.path = path;
                tree.environment.schematic = tree.root;
                tree.environment.schematicPath = path;
                tree.environment.connectivity = nullptr;
            }
            if (const auto leading = leadingUuid(*tree.root, tree.environment)) {
                if (tree.root->rootSheetId() && *leading != *tree.root->rootSheetId()) {
                    warnings.push_back(
                        {ErrorCode::InvalidValue, "the project has the UUID " + leading->str() + " for its top-level sheet \"" + tree.name +
                                                      "\", whose file has " + tree.root->rootSheetId()->str() +
                                                      ": what is recorded under the file's is not looked at"});
                }
                if (const auto [other, first] = named.emplace(leading->str(), tree.name); !first) {
                    warnings.push_back(
                        {ErrorCode::DuplicateEntry, "the top-level sheets \"" + other->second + "\" and \"" + tree.name + "\" have one UUID, " +
                                                        leading->str() + ", so what is below one can be taken for what is below the other"});
                }
            }
            out.push_back(std::move(tree));
        }
        return out;
    }

    std::vector<SchematicPage> joinedPages(const std::vector<ProjectTree>& trees, const UnreadSheet& onError) {
        std::vector<SchematicPage> out;
        for (const ProjectTree& tree : trees) {
            std::map<std::string, std::size_t> byPath;
            tree.root->forEachSheet(
                tree.environment,
                [&](const Schematic&, const SchematicSheet& sheet) {
                    SchematicPage page{sheet, tree.root, nullptr, std::nullopt, "/", out.size(), {}, {}, std::make_shared<RuleAreaReaches>()};
                    if (!sheet.parentPath) {
                        page.sheet.filePath = tree.path;
                        page.sheet.schematic = tree.document;
                        if (!tree.name.empty()) {
                            page.sheet.name = tree.name;
                            page.sheetPath = "/" + tree.name + "/";
                        }
                    } else if (const auto found = byPath.find(*sheet.parentPath); found != byPath.end()) {
                        page.parent = found->second;
                        const SchematicPage& parent = out[found->second];
                        page.placing = sheet.sheetId ? sheetItem(*parent.document, *sheet.sheetId) : nullptr;
                        page.sheetPath = parent.sheetPath + sheet.name.value_or("") + "/";
                    }
                    // A sheet's own document lives as long as its page holds it.
                    if (page.sheet.schematic) {
                        page.document = page.sheet.schematic.get();
                    }
                    byPath[sheet.path] = out.size();
                    out.push_back(std::move(page));
                },
                [&](const std::string& parentPath, const Error& error) {
                    if (onError) {
                        onError(parentPath, error);
                    }
                });
        }
        return out;
    }

    Result<ProjectSheets> ProjectSheets::read(Schematic& schematic, const Environment& from) {
        ProjectSheets out;
        out.schematic = &schematic;
        out.environment = from;
        out.environment.schematic = &schematic;
        if (!out.environment.schematicCache) {
            out.environment.schematicCache = std::make_shared<SchematicCache>();
        }
        if (out.environment.projectPath) {
            out.projectName = out.environment.projectPath->stem().string();
        }
        std::optional<Error> failed;
        const auto fail = [&failed](const Error& error) {
            if (!failed) {
                failed = error;
            }
        };
        out.trees = projectTrees(schematic, out.environment, out.warnings, fail);
        if (!failed) {
            out.pages = joinedPages(out.trees, [&fail](const std::string&, const Error& error) { fail(error); });
        }
        if (failed) {
            return std::unexpected(std::move(*failed));
        }
        for (const SchematicPage& page : out.pages) {
            if (out.fileOf.emplace(page.document, out.files.size()).second) {
                out.files.push_back({page.document, page.sheet.filePath, {}, {}, {}, {}, {}});
            }
        }

        // The numbers are repaired first, as the order depends on them.
        std::vector<std::optional<std::string>> recorded(out.pages.size());
        const std::vector<std::string> numbers = repairedPageNumbers(out.pages);
        for (std::size_t page = 0; page < out.pages.size(); ++page) {
            recorded[out.pages[page].walk] = std::exchange(out.pages[page].sheet.page, numbers[page]);
        }
        findReferenceSuffixes(out.pages, out.environment);
        out.pages = inPlotOrder(std::move(out.pages));
        for (const SchematicPage& page : out.pages) {
            out.recordedNumbers.push_back(std::move(recorded[page.walk]));
            out.sheetNames.try_emplace(page.sheet.path, page.sheetPath);
        }
        return out;
    }

    schematic::Item& ProjectSheets::editable(File& file, std::size_t index) {
        return file.edited.try_emplace(index, file.document->items()[index]).first->second;
    }

    const schematic::Item& ProjectSheets::itemOf(const File& file, std::size_t index) const {
        const auto found = file.edited.find(index);
        return found == file.edited.end() ? file.document->items()[index] : found->second;
    }

    Result<std::vector<schematic::ChangedSheet>> ProjectSheets::commit(const std::string& name) {
        const auto change = [&name](Schematic& document, File& file) {
            return document.transaction(name, [&file](Mutable<Schematic>& m) -> Result<void> {
                const std::vector<ItemId> ids = m.document().itemIds();
                for (auto& [index, item] : file.edited) {
                    if (auto replaced = m.replaceItem(ids[index], std::move(item)); !replaced) {
                        return replaced;
                    }
                }
                if (file.sheetInstances) {
                    m.setSheetInstances(std::move(*file.sheetInstances));
                }
                if (file.librarySymbols) {
                    m.setLibrarySymbols(std::move(*file.librarySymbols));
                }
                if (file.legacy) {
                    m._setLegacy(std::move(*file.legacy));
                }
                for (auto& item : file.added) {
                    m.addItem(std::move(item));
                }
                return {};
            });
        };
        std::vector<schematic::ChangedSheet> out;
        File* own = nullptr;
        for (File& file : files) {
            if (file.document == schematic) {
                own = &file;
            } else if (file.changes() && file.path) {
                auto document = std::make_shared<Schematic>(*file.document);
                if (auto changed = change(*document, file); !changed) {
                    return std::unexpected(changed.error());
                }
                out.push_back({*file.path, std::move(document)});
            }
        }
        if (own && own->changes()) {
            if (auto changed = change(*schematic, *own); !changed) {
                return std::unexpected(changed.error());
            }
        }
        for (const auto& sheet : out) {
            environment.schematicCache->set(sheet.path, sheet.schematic);
        }
        return out;
    }

}  // namespace qicad::detail
