// The text variables of a schematic's pages and symbols.
#include "Detail/SchematicText.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>

#include "KiCad/Indirect.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/Symbol.hpp"

namespace kicad::detail {

    namespace {

        /// How many cross-references deep the current expansion is.
        thread_local int crossReferenceDepth = 0;

        /// The cross-references being resolved further up the stack, by
        /// symbol, page and member.
        thread_local std::set<std::tuple<const schematic::SymbolInstanceItem*, std::string, std::string>> resolving;

        /// `text` lowered, ASCII letters only.
        std::string lowered(std::string text) {
            for (char& c : text) {
                if (c >= 'A' && c <= 'Z') {
                    c = static_cast<char>(c - 'A' + 'a');
                }
            }
            return text;
        }

        /// The non-private fields of `properties` by name, the first of each
        /// name.
        StringMap fieldsOf(const std::vector<schematic::Property>& properties) {
            StringMap out;
            for (const schematic::Property& property : properties) {
                if (!property.isPrivate) {
                    out.emplace(property.name, property.text.text);
                }
            }
            return out;
        }

        /// The value of the field `name` of `properties`, private or not.
        std::optional<std::string> fieldOf(const std::vector<schematic::Property>& properties, std::string_view name) {
            for (const schematic::Property& property : properties) {
                if (property.name == name) {
                    return property.text.text;
                }
            }
            return std::nullopt;
        }

        /// The definition field `name` of `definition`.
        std::optional<std::string> definitionField(const Symbol& definition, std::string_view name) {
            for (const auto& item : definition.items()) {
                if (const auto* property = std::get_if<schematic::Property>(&item); property && property->name == name) {
                    return property->text.text;
                }
            }
            return std::nullopt;
        }

        /// `text` split at its first `:`: all name, and no library, without one.
        std::pair<std::string, std::string> splitLibraryId(const std::string& text) {
            const std::size_t colon = text.find(':');
            return colon == std::string::npos ? std::pair(std::string{}, text) : std::pair(text.substr(0, colon), text.substr(colon + 1));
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

        /// `symbol`'s base reference on the use of its sheet at `sheetPath`.
        std::optional<std::string> baseReferenceOf(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
            if (const auto* instance = instanceOf(symbol, sheetPath); instance && instance->reference) {
                return instance->reference;
            }
            return fieldOf(symbol.properties, "Reference");
        }

        /// The unit `symbol` shows on the use of its sheet at `sheetPath`.
        std::int64_t unitOf(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
            if (const auto* instance = instanceOf(symbol, sheetPath); instance && instance->unit) {
                return *instance->unit;
            }
            return symbol.unit.value_or(1);
        }

        /// `symbol`'s displayed reference on the use of its sheet at
        /// `sheetPath`, placed in `document`.
        std::optional<std::string> displayedReferenceOf(const Schematic& document, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath,
                                                        const Environment& environment) {
            auto base = baseReferenceOf(symbol, sheetPath);
            if (base) {
                *base += unitSuffix(document.librarySymbol(symbol), unitOf(symbol, sheetPath), environment);
            }
            return base;
        }

        StringMap valuesOf(const Symbol* definition, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment) {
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
            const std::string suffix = unitSuffix(definition, unitOf(symbol, sheetPath), environment);
            if (auto base = baseReferenceOf(symbol, sheetPath)) {
                out["Reference"] = *base + suffix;
                out["REFERENCE"] = *base + suffix;
                out["SHORT_REFERENCE"] = *base;
            }
            out["UNIT"] = suffix;
            const auto copy = [&](const char* from, const char* to) {
                if (const auto found = out.find(from); found != out.end()) {
                    out[to] = found->second;
                }
            };
            copy("Value", "VALUE");
            copy("Footprint", "FOOTPRINT");
            copy("Datasheet", "DATASHEET");
            copy("Description", "DESCRIPTION");
            if (const auto footprint = out.find("Footprint"); footprint != out.end()) {
                auto [library, name] = splitLibraryId(footprint->second);
                out["FOOTPRINT_LIBRARY"] = std::move(library);
                out["FOOTPRINT_NAME"] = std::move(name);
            }
            auto [library, name] = splitLibraryId(symbol.libraryId);
            out["SYMBOL_LIBRARY"] = std::move(library);
            out["SYMBOL_NAME"] = std::move(name);
            if (definition) {
                out["SYMBOL_DESCRIPTION"] = definitionField(*definition, "Description").value_or("");
                out["SYMBOL_KEYWORDS"] = definitionField(*definition, "ki_keywords").value_or("");
            }
            return out;
        }

        Environment symbolScope(const Environment& environment, StringMap values) {
            return environment.withTextScope({}, [values = std::move(values)](const std::string& name) { return symbolValue(values, name); });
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

        /// A symbol found on a page.
        struct Target {
            const schematic::SymbolInstanceItem* symbol = nullptr;
            std::size_t page = 0;
        };

        /// The symbol `target` names among `pages` (see schematicCrossReference()).
        std::optional<Target> findTarget(const std::vector<SchematicPage>& pages, const Environment& environment, const std::string& target) {
            std::optional<Target> byParent;
            for (const bool byPath : {true, false}) {
                for (std::size_t index = 0; index < pages.size(); ++index) {
                    const SchematicPage& page = pages[index];
                    for (const schematic::Item& item : page.document->items()) {
                        const auto* symbol = kicad::getIf<schematic::SymbolInstanceItem>(&item);
                        if (!symbol) {
                            continue;
                        }
                        if (byPath) {
                            if (symbol->uuid() && page.sheet.path + "/" + symbol->uuid()->str() == target) {
                                return Target{symbol, index};
                            }
                            continue;
                        }
                        const auto reference = displayedReferenceOf(*page.document, *symbol, page.sheet.path, environment);
                        if (!reference) {
                            continue;
                        }
                        if (*reference == target) {
                            return Target{symbol, index};
                        }
                        // The last parent reference with a one-letter suffix.
                        if (reference->size() == target.size() + 1 && reference->starts_with(target) && reference->back() >= 'A' && reference->back() <= 'Z') {
                            byParent = Target{symbol, index};
                        }
                    }
                }
            }
            return byParent;
        }

    }  // namespace

    std::string unitSuffix(const Symbol* definition, std::int64_t unit, const Environment& environment) {
        if (!definition) {
            return {};
        }
        std::int64_t units = 0;
        std::optional<std::string> unitName;
        for (const auto& item : definition->items()) {
            const auto* body = std::get_if<schematic::SymbolBody>(&item);
            if (!body) {
                continue;
            }
            if (const auto unitAndStyle = schematic::bodyUnitAndStyle(*definition, *body)) {
                units = std::max(units, unitAndStyle->first);
                if (unitAndStyle->first == unit && body->unitName && !unitName) {
                    unitName = body->unitName;
                }
            }
        }
        if (units <= 1) {
            return {};
        }
        std::int64_t separator = 0;
        std::int64_t first = 'A';
        if (environment.project && environment.project->schematicSettings()) {
            const auto& settings = *environment.project->schematicSettings();
            separator = settings.subpartIdSeparator.value_or(0);
            first = settings.subpartFirstId.value_or('A');
        }
        std::string out;
        if (separator > 0 && separator < 128) {
            out += static_cast<char>(separator);
        }
        if (unitName) {
            return out + *unitName;
        }
        if (first >= '0' && first <= '9') {
            return out + std::to_string(unit - 1 + (first - '0'));
        }
        const bool lower = first >= 'a' && first <= 'z';
        const char base = lower ? 'a' : 'A';
        // Counted bijectively in base 26 from the first identifier.
        std::int64_t n = unit - 1 + ((lower || (first >= 'A' && first <= 'Z')) ? first - base : 0);
        if (n < 0) {
            return out;
        }
        std::string letters;
        for (++n; n > 0; n = (n - 1) / 26) {
            letters.insert(letters.begin(), static_cast<char>(base + (n - 1) % 26));
        }
        return out + letters;
    }

    std::vector<SchematicPage> schematicPages(const Schematic& root, const Environment& environment,
                                              const std::function<void(const std::string& parentPath, const Error& error)>& onError) {
        std::vector<SchematicPage> pages;
        std::map<std::string, std::size_t> byPath;
        root.forEachSheet(
            environment,
            [&](const Schematic& document, const SchematicSheet& sheet) {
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
            },
            [&](const std::string& parentPath, const Error& error) {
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
        values["SHEETNAME"] = page.sheet.name.value_or(page.parent ? "" : "Root");
        values["SHEETPATH"] = page.sheetPath;
        if (page.sheet.filePath) {
            values["FILENAME"] = page.sheet.filePath->filename().string();
        } else if (environment.schematicPath) {
            values["FILENAME"] = environment.schematicPath->filename().string();
        }
        addTitleBlock(values, page.document->titleBlock());
        return out.withTextScope(std::move(values));
    }

    StringMap symbolValues(const Schematic& document, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment) {
        return valuesOf(document.librarySymbol(symbol), symbol, sheetPath, environment);
    }

    StringMap symbolValues(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath, const Environment& environment) {
        return valuesOf(nullptr, symbol, sheetPath, environment);
    }

    std::optional<std::string> symbolValue(const StringMap& values, const std::string& name) {
        if (const auto exact = values.find(name); exact != values.end()) {
            return exact->second;
        }
        constexpr std::string_view prefix = "PROPERTY.";
        std::string wanted = lowered(name);
        if (lowered(name.substr(0, std::min(name.size(), prefix.size()))) == lowered(std::string(prefix))) {
            wanted = wanted.substr(prefix.size());
            std::ranges::replace(wanted, '_', ' ');
        }
        for (const auto& [key, value] : values) {
            if (lowered(key) == wanted) {
                return value;
            }
        }
        return std::nullopt;
    }

    Environment inSymbolScope(const Environment& environment, const Schematic& document, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
        return symbolScope(environment, symbolValues(document, symbol, sheetPath, environment));
    }

    Environment inSymbolScope(const Environment& environment, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
        return symbolScope(environment, symbolValues(symbol, sheetPath, environment));
    }

    Environment inFieldScope(const Environment& environment, const std::vector<schematic::Property>& fields) {
        return environment.withTextScope(fieldsOf(fields));
    }

    std::optional<std::string> schematicCrossReference(const std::vector<SchematicPage>& pages, const Environment& environment, const std::string& name) {
        const std::size_t colon = name.find(':');
        if (colon == std::string::npos || crossReferenceDepth >= std::max(environment.textVariableDepth, 0) + 1) {
            return std::nullopt;
        }
        const std::string target = name.substr(0, colon);
        const std::string member = name.substr(colon + 1);
        const auto found = findTarget(pages, environment, target);
        if (!found) {
            return target.starts_with('/') ? "<Unknown reference: " + target + ">" : "<Unresolved: " + target + ">";
        }
        const SchematicPage& page = pages[found->page];
        const StringMap values = symbolValues(*page.document, *found->symbol, page.sheet.path, environment);
        const auto value = symbolValue(values, member);
        if (!value) {
            return "<Unresolved: " + target + ":" + member + ">";
        }
        const auto key = std::tuple(found->symbol, page.sheet.path, member);
        if (!resolving.insert(key).second) {
            return std::nullopt;
        }
        // Shown in its own place: the asking text's scopes left out.
        Environment own = environment;
        own.textVariables.clear();
        own.textResolvers.clear();
        ++crossReferenceDepth;
        std::string shown = symbolScope(inSheetScope(own, pages, found->page), values).shownText(*value);
        --crossReferenceDepth;
        resolving.erase(key);
        return shown;
    }

}  // namespace kicad::detail
