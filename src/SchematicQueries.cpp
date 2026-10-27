// Finding things in a schematic.
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "KiCad/Schematic.hpp"

namespace kicad {

    namespace {

        /// Collects the nets of schematic sheets, each once, in order of first use.
        class NetCollector {
        public:
            /// The nets `schematic`'s labels and power symbols name, local names
            /// qualified by `scope` (the sheet's path of sheet names, ending in "/").
            void add(const Schematic& schematic, const std::string& scope) {
                for (const auto& item : schematic.items()) {
                    if (const auto* text = std::get_if<schematic::TextItem>(&item)) {
                        switch (text->kind) {
                            case schematic::TextKind::GlobalLabel:
                                note(text->text.text);
                                break;
                            case schematic::TextKind::Label:
                            case schematic::TextKind::HierarchicalLabel:
                                note(scope + text->text.text);
                                break;
                            case schematic::TextKind::Text:
                            case schematic::TextKind::DirectiveLabel:
                                break;
                        }
                    } else if (const auto* symbol = std::get_if<schematic::SymbolInstanceItem>(&item); symbol != nullptr) {
                        addPower(schematic, *symbol, scope);
                    }
                }
            }

            /// The sheets of `tree` and everything placed in them; `root` is the
            /// schematic of a tree without one of its own.
            void add(const SchematicTree& tree, const Schematic& root, const std::string& scope) {
                add(tree.schematic ? *tree.schematic : root, scope);
                for (const auto& child : tree.children) {
                    if (child) {
                        add(*child, root, scope + child->name.value_or("") + "/");
                    }
                }
            }

            std::vector<NetName> nets;

        private:
            void note(const std::string& name) {
                if (!name.empty() && _seen.insert(name).second) {
                    nets.push_back(NetName{name});
                }
            }

            void addPower(const Schematic& schematic, const schematic::SymbolInstanceItem& symbol, const std::string& scope) {
                const std::string& id = symbol.libraryName ? *symbol.libraryName : symbol.libraryId;
                for (const auto& entry : schematic.librarySymbols()) {
                    const auto* definition = std::get_if<Symbol>(&entry);
                    if (definition == nullptr || definition->libraryId() != id) {
                        continue;
                    }
                    if (!definition->power()) {
                        return;
                    }
                    for (const auto& property : symbol.properties) {
                        if (property.name == "Value") {
                            note(*definition->power() == schematic::PowerKind::Local ? scope + property.text.text : property.text.text);
                        }
                    }
                    return;
                }
            }

            std::set<std::string> _seen;
        };

    }  // namespace

    const std::vector<NetName>& Schematic::nets() const {
        return _nets.get(revision(), [this] {
            std::vector<NetName> nets;
            std::set<std::string> seen;
            for (const auto& item : items()) {
                const auto* text = std::get_if<schematic::TextItem>(&item);
                if (text == nullptr || text->kind == schematic::TextKind::Text || text->kind == schematic::TextKind::DirectiveLabel) {
                    continue;
                }
                if (seen.insert(text->text.text).second) {
                    nets.push_back(NetName{text->text.text});
                }
            }
            return nets;
        });
    }

    std::vector<NetName> Schematic::nets(const Environment& environment) const {
        NetCollector collector;
        collector.add(hierarchy(environment), *this, "/");
        return std::move(collector.nets);
    }

}  // namespace kicad
