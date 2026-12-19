/// @file
/// Saving the page numbers a schematic's sheets have once repaired, as
/// `docs/Schematic File Format.md` describes under "Load-time page number
/// repair" (see detail::repairedPageNumbers()).
#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "Detail/ProjectSheets.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/PageNumbers.hpp"

namespace qicad {

    namespace {

        using detail::ProjectSheets;
        using detail::SchematicPage;

        /// Records `number` as that of the top-level sheet at `path`, in its own
        /// file.
        void recordOwnNumber(ProjectSheets::File& file, const std::string& path, const std::string& number) {
            auto& records = file.sheetInstances ? *file.sheetInstances : file.sheetInstances.emplace(file.document->sheetInstances());
            auto own = std::ranges::find_if(records, [&](const auto& record) { return detail::isOwnRecord(record, *file.document, path); });
            if (own == records.end()) {
                schematic::SheetInstance record;
                record.path = "/";
                own = records.insert(records.begin(), std::move(record));
            }
            own->page = number;
        }

        /// Records `number` as that of the use of a sheet `page` is, in the sheet
        /// symbol placing it.
        void recordNumber(ProjectSheets& project, const SchematicPage& page, const std::string& number) {
            const SchematicPage& parent = project.pages[*page.parent];
            const auto& items = parent.document->items();
            const auto placed = std::ranges::find_if(items, [&page](const auto& item) { return qicad::getIf<schematic::SheetItem>(&item) == page.placing; });
            auto& file = project.files[project.fileOf.at(parent.document)];
            auto& sheet = qicad::get<schematic::SheetItem>(project.editable(file, static_cast<std::size_t>(placed - items.begin())));
            // A record converted from an older file has the sheet's own path.
            const auto isUse = [&](const schematic::SheetInstance& record) {
                return record.path == parent.sheet.path || record.path == page.sheet.path;
            };
            const auto [in, at] = project.recordOf(sheet.instances, parent.sheet.path, isUse);
            sheet.instances[in].paths[at].page = number;
        }

    }  // namespace

    Result<schematic::PageNumberReport> Schematic::renumberPages(const Environment& environment) {
        auto project = ProjectSheets::read(*this, environment);
        if (!project) {
            return std::unexpected(project.error());
        }
        schematic::PageNumberReport report;
        // Each record once: the file it is in, and the use it is of.
        std::set<std::pair<const Schematic*, std::string>> seen;
        for (std::size_t index = 0; index < project->pages.size(); ++index) {
            const SchematicPage& page = project->pages[index];
            const std::string number = page.sheet.page.value_or("");
            const Schematic* holder = page.parent ? project->pages[*page.parent].document : page.document;
            if (project->recordedNumbers[index] == number || !seen.emplace(holder, page.sheet.path).second) {
                continue;
            }
            if (!page.parent) {
                recordOwnNumber(project->files[project->fileOf.at(page.document)], page.sheet.path, number);
            } else if (page.placing) {
                recordNumber(*project, page, number);
            }
            report.changes.push_back({page.sheet.path, page.sheetPath, project->recordedNumbers[index], number});
        }
        auto changed = project->commit("Renumber pages");
        if (!changed) {
            return std::unexpected(changed.error());
        }
        report.sheets = std::move(*changed);
        report.warnings = std::move(project->warnings);
        return report;
    }

}  // namespace qicad
