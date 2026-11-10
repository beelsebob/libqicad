// The text variables of a schematic's pages and symbols.
#include "Detail/SchematicText.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <tuple>
#include <string>
#include <utility>

#include "KiCad/Indirect.hpp"
#include "KiCad/Schematic/Property.hpp"

namespace kicad::detail {

    namespace {

        /// How many cross-references deep the current expansion is.
        thread_local int crossReferenceDepth = 0;

        /// The cross-references being resolved further up the stack, by
        /// symbol, page and field.
        thread_local std::set<std::tuple<const schematic::SymbolInstanceItem*, std::string, std::string>> resolving;

        /// The fields of `properties` by name, the first of each name.
        StringMap fieldsOf(const std::vector<schematic::Property>& properties) {
            StringMap out;
            for (const schematic::Property& property : properties) {
                out.emplace(property.name, property.text.text);
            }
            return out;
        }

        /// The sheet symbol whose UUID is `id` in `document`, or null.
        const schematic::SheetItem* sheetItem(const Schematic& document, const Uuid& id) {
            for (const schematic::Item& item : document.items()) {
                if (const auto* sheet = kicad::getIf<schematic::SheetItem>(&item); sheet && sheet->uuid() == id) {
                    return sheet;
                }
            }
            return nullptr;
        }

        /// The instance recorded for `symbol` on the use of its sheet at
        /// `sheetPath`, in any project, or null.
        const schematic::SymbolSheetInstance* instanceOf(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
            for (const auto& project : symbol.instances) {
                for (const auto& instance : project.paths) {
                    if (instance.path == sheetPath) {
                        return &instance;
                    }
                }
            }
            return nullptr;
        }

        /// `symbol`'s reference on the use of its sheet at `sheetPath`.
        std::optional<std::string> referenceOf(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
            if (const auto* instance = instanceOf(symbol, sheetPath); instance && instance->reference) {
                return instance->reference;
            }
            for (const schematic::Property& property : symbol.properties) {
                if (property.name == "Reference") {
                    return property.text.text;
                }
            }
            return std::nullopt;
        }

        void addTitleBlock(StringMap& values, const std::optional<TitleBlock>& titleBlock) {
            const auto add = [&](const std::string& name, const std::optional<std::string>& value) { values.emplace(name, value.value_or("")); };
            add("TITLE", titleBlock ? titleBlock->title : std::nullopt);
            add("ISSUE_DATE", titleBlock ? titleBlock->date : std::nullopt);
            add("REVISION", titleBlock ? titleBlock->revision : std::nullopt);
            add("COMPANY", titleBlock ? titleBlock->company : std::nullopt);
            for (int index = 1; index <= 9; ++index) {
                std::optional<std::string> comment;
                if (titleBlock) {
                    if (const auto found = titleBlock->comments.find(index); found != titleBlock->comments.end()) {
                        comment = found->second;
                    }
                }
                add("COMMENT" + std::to_string(index), comment);
            }
        }

    }  // namespace

    std::vector<SchematicPage> schematicPages(const Schematic& root, const Environment& environment,
                                              const std::function<void(const std::string& parentPath, const Error& error)>& onError) {
        std::vector<SchematicPage> pages;
        std::map<std::string, std::size_t> byPath;
        root.forEachSheet(environment, [&](const Schematic& document, const SchematicSheet& sheet) {
            SchematicPage page{sheet, &document, nullptr, std::nullopt, "/"};
            if (sheet.parentPath) {
                if (const auto found = byPath.find(*sheet.parentPath); found != byPath.end()) {
                    page.parent = found->second;
                    const SchematicPage& parent = pages[found->second];
                    page.placing = sheet.sheetId ? sheetItem(*parent.document, *sheet.sheetId) : nullptr;
                    page.sheetPath = parent.sheetPath + sheet.name.value_or("") + "/";
                }
            }
            // A sheet's own document lives as long as its page holds it.
            page.document = sheet.schematic ? sheet.schematic.get() : &root;
            byPath[sheet.path] = pages.size();
            pages.push_back(std::move(page));
        }, [&](const std::string& parentPath, const Error& error) {
            if (onError) {
                onError(parentPath, error);
            }
        });
        return pages;
    }

    Environment inSheetScope(const Environment& environment, const std::vector<SchematicPage>& pages, std::size_t index) {
        // Outermost first, as each scope is searched before those already added.
        std::vector<std::size_t> chain;
        for (std::optional<std::size_t> at = index; at; at = pages[*at].parent) {
            chain.push_back(*at);
        }
        Environment out = environment;
        for (auto at = chain.rbegin(); at != chain.rend(); ++at) {
            if (pages[*at].placing) {
                out = out.withTextScope(fieldsOf(pages[*at].placing->properties));
            }
        }
        const SchematicPage& page = pages[index];
        StringMap values;
        values["#"] = page.sheet.page.value_or("");
        values["##"] = std::to_string(pages.size());
        values["SHEETNAME"] = page.sheet.name.value_or("");
        values["SHEETPATH"] = page.sheetPath;
        if (page.sheet.filePath) {
            values["FILENAME"] = page.sheet.filePath->filename().string();
        } else if (environment.schematicPath) {
            values["FILENAME"] = environment.schematicPath->filename().string();
        }
        addTitleBlock(values, page.document->titleBlock());
        return out.withTextScope(std::move(values));
    }

    StringMap symbolValues(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment) {
        StringMap out = fieldsOf(symbol.properties);
        const schematic::SymbolSheetInstance* instance = instanceOf(symbol, sheetPath);
        if (instance && environment.variant) {
            for (const schematic::Variant& variant : instance->variants) {
                if (variant.name != *environment.variant) {
                    continue;
                }
                for (const VariantField& field : variant.fields) {
                    out[field.name] = field.value;
                }
            }
        }
        if (auto reference = referenceOf(symbol, sheetPath)) {
            out["Reference"] = *reference;
            out["REFERENCE"] = *reference;
        }
        if (const auto value = out.find("Value"); value != out.end()) {
            out["VALUE"] = value->second;
        }
        if (const auto footprint = out.find("Footprint"); footprint != out.end()) {
            out["FOOTPRINT"] = footprint->second;
        }
        const std::optional<std::int64_t> unit = instance && instance->unit ? instance->unit : symbol.unit;
        if (unit) {
            out["UNIT"] = std::to_string(*unit);
        }
        return out;
    }

    Environment inSymbolScope(const Environment& environment, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
        return environment.withTextScope(symbolValues(symbol, sheetPath, environment));
    }

    std::optional<std::string> schematicCrossReference(const std::vector<SchematicPage>& pages, const Environment& environment, const std::string& name) {
        const std::size_t colon = name.find(':');
        if (colon == std::string::npos || crossReferenceDepth >= std::max(environment.textVariableDepth, 0) + 1) {
            return std::nullopt;
        }
        const std::string target = name.substr(0, colon);
        const std::string field = name.substr(colon + 1);
        for (std::size_t index = 0; index < pages.size(); ++index) {
            const SchematicPage& page = pages[index];
            for (const schematic::Item& item : page.document->items()) {
                const auto* symbol = kicad::getIf<schematic::SymbolInstanceItem>(&item);
                if (!symbol || referenceOf(*symbol, page.sheet.path) != target) {
                    continue;
                }
                const StringMap values = symbolValues(*symbol, page.sheet.path, environment);
                const auto found = values.find(field);
                if (found == values.end()) {
                    return std::nullopt;
                }
                const auto key = std::tuple(symbol, page.sheet.path, field);
                if (!resolving.insert(key).second) {
                    return std::nullopt;
                }
                // Shown in its own place: the asking text's scopes left out.
                Environment own = environment;
                own.textVariables.clear();
                own.textResolvers.clear();
                ++crossReferenceDepth;
                std::string shown = inSymbolScope(inSheetScope(own, pages, index), *symbol, page.sheet.path).shownText(found->second);
                --crossReferenceDepth;
                resolving.erase(key);
                return shown;
            }
        }
        return std::nullopt;
    }

}  // namespace kicad::detail
