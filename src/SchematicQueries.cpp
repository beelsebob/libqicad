/// @file
/// Finding things in a schematic.
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/SchematicText.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Symbol.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad {

    namespace {

        /// Collects nets, each once, in order of first use.
        class NetCollector {
        public:
            /// Whether `name` was not noted before.
            bool note(const std::string& name) {
                if (name.empty() || !_seen.insert(name).second) {
                    return false;
                }
                nets.push_back(NetName{name});
                return true;
            }

            std::vector<NetName> nets;

        private:
            std::set<std::string> _seen;
        };

    }  // namespace

    const Symbol* Schematic::librarySymbol(std::string_view id) const {
        for (const auto& entry : librarySymbols()) {
            const auto* definition = qicad::getIf<Symbol>(&entry);
            if (definition != nullptr && definition->libraryId() == id) {
                return definition;
            }
        }
        return nullptr;
    }

    const Symbol* Schematic::librarySymbol(const schematic::SymbolInstanceItem& symbol) const {
        return librarySymbol(symbol.libraryName ? *symbol.libraryName : symbol.libraryId);
    }

    const std::vector<NetName>& Schematic::nets() const {
        return _nets.get(revision(), [this] {
            NetCollector collector;
            for (const auto& item : items()) {
                const auto* text = qicad::getIf<schematic::TextItem>(&item);
                if (text != nullptr && text->kind != schematic::TextKind::Text && text->kind != schematic::TextKind::DirectiveLabel) {
                    collector.note(text->text.text);
                }
            }
            return std::move(collector.nets);
        });
    }

    const std::vector<Schematic::SheetNet>& Schematic::sheetNets() const {
        return _sheetNets.get(revision(), [this] {
            std::vector<SheetNet> nets;
            std::set<std::pair<bool, std::string>> seen;
            const auto note = [&](const std::string& name, bool local) {
                if (!name.empty() && seen.emplace(local, name).second) {
                    nets.push_back(SheetNet{name, local});
                }
            };
            for (const auto& item : items()) {
                if (const auto* text = qicad::getIf<schematic::TextItem>(&item)) {
                    switch (text->kind) {
                        case schematic::TextKind::GlobalLabel:
                            note(text->text.text, false);
                            break;
                        case schematic::TextKind::Label:
                        case schematic::TextKind::HierarchicalLabel:
                            note(text->text.text, true);
                            break;
                        case schematic::TextKind::Text:
                        case schematic::TextKind::DirectiveLabel:
                            break;
                    }
                } else if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item)) {
                    const auto* definition = librarySymbol(*symbol);
                    if (definition == nullptr || !definition->power()) {
                        continue;
                    }
                    for (const auto& property : symbol->properties) {
                        if (property.name == "Value") {
                            note(property.text.text, *definition->power() == schematic::PowerKind::Local);
                        }
                    }
                }
            }
            return nets;
        });
    }

    std::vector<NetName> Schematic::nets(const Environment& environment) const {
        NetCollector collector;
        // Each sheet's local nets are qualified by its scope, its path of sheet
        // names ending in "/", a `/` in a name spelled `{slash}`; a parent is
        // always visited before its sheets.
        const auto escaped = [](const std::string& name) {
            std::string out;
            for (const char c : name) {
                out += c == '/' ? std::string("{slash}") : std::string(1, c);
            }
            return out;
        };
        const std::vector<detail::SchematicPage> pages = detail::recordedPages(*this, environment);
        std::vector<std::string> scopes;
        for (const detail::SchematicPage& page : pages) {
            // The only top-level sheet has no name.
            const std::string name = page.sheet.name || page.parent ? escaped(page.sheet.name.value_or("")) + "/" : std::string();
            scopes.push_back((page.parent ? scopes[*page.parent] : std::string("/")) + name);
            for (const auto& net : page.document->sheetNets()) {
                collector.note(net.local ? scopes.back() + net.name : net.name);
            }
        }
        return std::move(collector.nets);
    }

}  // namespace qicad
