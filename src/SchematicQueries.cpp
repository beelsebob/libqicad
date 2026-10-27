// Finding things in a schematic.
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "KiCad/Schematic.hpp"

namespace kicad {

    namespace {

        /// The definition a placed symbol uses, from the schematic's cache (by
        /// `lib_name`, else `lib_id`), or nullptr.
        const Symbol* definitionOf(const Schematic& schematic, const schematic::SymbolInstanceItem& symbol) {
            const std::string& id = symbol.libraryName ? *symbol.libraryName : symbol.libraryId;
            for (const auto& entry : schematic.librarySymbols()) {
                const auto* definition = std::get_if<Symbol>(&entry);
                if (definition != nullptr && definition->libraryId() == id) {
                    return definition;
                }
            }
            return nullptr;
        }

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

    const std::vector<NetName>& Schematic::nets() const {
        return _nets.get(revision(), [this] {
            NetCollector collector;
            for (const auto& item : items()) {
                const auto* text = std::get_if<schematic::TextItem>(&item);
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
                if (const auto* text = std::get_if<schematic::TextItem>(&item)) {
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
                } else if (const auto* symbol = std::get_if<schematic::SymbolInstanceItem>(&item)) {
                    const auto* definition = definitionOf(*this, *symbol);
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
        // Each sheet's own nets, local ones qualified by `scope` (the sheet's
        // path of sheet names, ending in "/").
        const auto add = [&](this const auto& self, const SchematicTree& tree, const std::string& scope) -> void {
            for (const auto& net : (tree.schematic ? *tree.schematic : *this).sheetNets()) {
                collector.note(net.local ? scope + net.name : net.name);
            }
            for (const auto& child : tree.children) {
                if (child) {
                    self(*child, scope + child->name.value_or("") + "/");
                }
            }
        };
        add(hierarchy(environment), "/");
        return std::move(collector.nets);
    }

}  // namespace kicad
