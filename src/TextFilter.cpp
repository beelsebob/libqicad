/// @file
/// Finding items by the text in them, and by expressions:
/// Schematic::filterItems() and Board::filterItems(), and itemValues() and
/// itemFieldNames() of both.
#include "QiCad/TextFilter.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/FootprintVariables.hpp"
#include "Detail/SchematicJobs.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintModification.hpp"
#include "QiCad/Board/ItemModification.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/ItemQuery.hpp"
#include "QiCad/Modification.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/ItemModification.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Schematic/SymbolModification.hpp"

namespace qicad {

    namespace {

        /// Offers an item's texts to a filter one by one, until one passes.
        class Search {
        public:
            explicit Search(const TextFilter& filter) : _filter(&filter) {}

            /// Offers `text`, unless it is empty or an earlier one passed.
            void offer(ItemTextKind kind, std::string_view name, std::string text) {
                if (_found || text.empty()) {
                    return;
                }
                ItemText offered{kind, std::string(name), std::move(text)};
                if ((*_filter)(offered)) {
                    _found = std::move(offered);
                }
            }

            /// Whether one has passed.
            [[nodiscard]] bool found() const { return _found.has_value(); }

            /// The one that did; there must be one.
            [[nodiscard]] ItemText take() { return std::move(*_found); }

        private:
            const TextFilter* _filter;
            std::optional<ItemText> _found;
        };

        /// `text` as `scope` gives the environment that shows it, which is asked
        /// for only when the text has a variable.
        template <class Scope>
        std::string shown(const std::string& text, const Scope& scope) {
            return text.find("${") == std::string::npos ? text : scope().shownText(text);
        }

        /// A value worked out when it is first asked for.
        template <class Make>
        class Lazy {
        public:
            explicit Lazy(Make make) : _make(std::move(make)) {}

            const auto& operator()() const {
                if (!_value) {
                    _value.emplace(_make());
                }
                return *_value;
            }

        private:
            Make _make;
            mutable std::optional<std::invoke_result_t<Make>> _value;
        };

        /// The field that lists the pages a global label is on: worked out, not written.
        constexpr std::string_view pageListFields[] = {"Intersheetrefs", "Intersheet References"};

        /// Offers the fields of an item but its reference: `first`, the one to
        /// look at first, then the others in order.
        template <class Scope>
        void offerFields(Search& search, const std::vector<schematic::Property>& fields, std::string_view first, const Scope& scope) {
            for (const bool leading : {true, false}) {
                for (const auto& field : fields) {
                    if ((field.name == first) == leading && std::ranges::find(pageListFields, field.name) == std::end(pageListFields)) {
                        search.offer(ItemTextKind::Field, field.name, shown(field.text.text, scope));
                    }
                }
            }
        }

        /// Offers the pins that `symbol`, defined by `definition`, shows as its unit `unit`.
        void offerPins(Search& search, const schematic::SymbolInstanceItem& symbol, const Symbol& definition, std::int64_t unit) {
            const std::int64_t style = symbol.bodyStyle.value_or(1);
            for (const auto& child : definition.items()) {
                const auto* body = qicad::getIf<schematic::SymbolBody>(&child);
                const auto shows = body != nullptr ? schematic::bodyUnitAndStyle(definition, *body) : std::nullopt;
                if (!shows || (shows->first != 0 && shows->first != unit) || (shows->second != 0 && shows->second != style)) {
                    continue;
                }
                for (const auto& item : body->items) {
                    const auto* pin = qicad::getIf<schematic::LibraryPin>(&item);
                    if (pin == nullptr) {
                        continue;
                    }
                    const std::string number = pin->number ? pin->number->text.text : std::string();
                    const auto placed = std::ranges::find(symbol.pins, number, &schematic::SymbolInstancePin::number);
                    std::string name = placed != symbol.pins.end() && placed->alternate ? *placed->alternate : pin->name ? pin->name->text.text : std::string();
                    // The name of a pin without one.
                    if (name != "~") {
                        search.offer(ItemTextKind::PinName, number, std::move(name));
                    }
                }
            }
        }

        /// The unit of `symbol` on the use of its sheet at `path`.
        std::int64_t unitOn(const schematic::SymbolInstanceItem& symbol, std::string_view path) {
            for (const auto& project : symbol.instances) {
                for (const auto& instance : project.paths) {
                    if (instance.path == path && instance.unit) {
                        return *instance.unit;
                    }
                }
            }
            return symbol.unit.value_or(1);
        }

        /// Offers the texts of the cells of `table`.
        template <class Table, class Scope>
        void offerCells(Search& search, const Table& table, const Scope& scope) {
            for (const auto& cell : table.cells) {
                search.offer(ItemTextKind::Text, {}, shown(cell.text.text, scope));
            }
        }

        /// Offers what a dimension says besides its measurement.
        template <class Scope>
        void offerDimension(Search& search, const board::DimensionItem& dimension, const Scope& scope) {
            if (dimension.format) {
                for (const auto& text : {dimension.format->overrideValue, dimension.format->prefix, dimension.format->suffix}) {
                    search.offer(ItemTextKind::Text, {}, shown(text.value_or(""), scope));
                }
            }
            if (dimension.type == board::DimensionType::Leader && dimension.text) {
                search.offer(ItemTextKind::Text, {}, shown(dimension.text->text.text, scope));
            }
        }

        /// Offers the texts of `item`, of a board or a footprint, when it is of
        /// a type that both have.
        template <class Item, class Scope>
        void offerDrawn(Search& search, const Item& item, const Scope& scope) {
            if (const auto* box = qicad::getIf<board::TextBoxItem>(&item)) {
                search.offer(ItemTextKind::Text, {}, shown(box->text.text, scope));
            } else if (const auto* table = qicad::getIf<board::TableItem>(&item)) {
                offerCells(search, *table, scope);
            } else if (const auto* dimension = qicad::getIf<board::DimensionItem>(&item)) {
                offerDimension(search, *dimension, scope);
            } else if (const auto* barcode = qicad::getIf<board::BarcodeItem>(&item)) {
                search.offer(ItemTextKind::Text, {}, shown(barcode->text.value_or(""), scope));
            } else if (const auto* zone = qicad::getIf<board::ZoneItem>(&item)) {
                search.offer(ItemTextKind::Name, {}, zone->name);
            }
        }

        /// What a field or text of a footprint is called; empty for one with no name.
        std::string_view nameOf(const board::FootprintItem& child) {
            if (const auto* field = qicad::getIf<board::FootprintProperty>(&child)) {
                return field->name;
            }
            const auto* text = qicad::getIf<board::FootprintText>(&child);
            return text != nullptr && text->role == board::TextRole::Value       ? "Value"
                   : text != nullptr && text->role == board::TextRole::Reference ? "Reference"
                                                                                 : "";
        }

        /// Offers the texts of `footprint` but its pads': its reference, its
        /// value, its other fields, its library ID, then what is drawn in it.
        template <class Scope>
        void offerFootprint(Search& search, const board::FootprintInstanceItem& footprint, const Environment& environment, const Scope& scope) {
            const auto& children = footprint.footprint.items;
            search.offer(ItemTextKind::Field, "Reference", std::string(footprint.reference(environment)));
            const auto offerField = [&](const board::FootprintItem& child, std::string_view name) {
                const auto* field = qicad::getIf<board::FootprintProperty>(&child);
                const auto* text = qicad::getIf<board::FootprintText>(&child);
                if (field != nullptr || text != nullptr) {
                    search.offer(ItemTextKind::Field, name, shown((field != nullptr ? field->attributes : text->attributes).text.text, scope));
                }
            };
            for (const auto& child : children) {
                if (nameOf(child) == "Value") {
                    offerField(child, "Value");
                }
            }
            for (const auto& child : children) {
                const std::string_view name = nameOf(child);
                if (!name.empty() && name != "Reference" && name != "Value" && name != "ki_fp_filters") {
                    offerField(child, name);
                }
            }
            search.offer(ItemTextKind::LibraryId, {}, footprint.footprint.libraryId);
            for (const auto& child : children) {
                if (const auto* text = qicad::getIf<board::FootprintText>(&child); text != nullptr && text->role == board::TextRole::User) {
                    search.offer(ItemTextKind::Text, {}, shown(text->attributes.text.text, scope));
                }
                offerDrawn(search, child, scope);
            }
        }

        /// Offers the texts of `item`, on `page`; a sheet's but its pins'.
        /// `sheetScope` and `status` give the page's scope and status.
        template <class Scope, class Status>
        void offerItem(Search& search, const schematic::Item& item, const detail::SchematicPage& page, const Environment& environment, const Scope& sheetScope,
                       const Status& status) {
            if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item)) {
                const Lazy scope([&] { return detail::inSymbolScope(sheetScope(), *page.document, *symbol, page.sheet.path, status()); });
                search.offer(ItemTextKind::Field, "Reference", std::string(symbol->reference(page.sheet.path, environment)));
                std::vector<schematic::Property> fields;
                std::ranges::copy_if(symbol->properties, std::back_inserter(fields),
                                     [](const schematic::Property& field) { return field.name != "Reference" && !field.isPrivate; });
                offerFields(search, fields, "Value", scope);
                search.offer(ItemTextKind::LibraryId, {}, symbol->libraryId);
                if (const Symbol* definition = search.found() ? nullptr : page.document->librarySymbol(*symbol)) {
                    offerPins(search, *symbol, *definition, unitOn(*symbol, page.sheet.path));
                }
            } else if (const auto* text = qicad::getIf<schematic::TextItem>(&item)) {
                const Lazy scope([&] { return detail::inFieldScope(sheetScope(), text->properties); });
                search.offer(ItemTextKind::Text, {}, shown(text->text.text, scope));
                offerFields(search, text->properties, {}, scope);
            } else if (const auto* box = qicad::getIf<schematic::TextBoxItem>(&item)) {
                search.offer(ItemTextKind::Text, {}, shown(box->text.text, sheetScope));
            } else if (const auto* table = qicad::getIf<schematic::TableItem>(&item)) {
                offerCells(search, *table, sheetScope);
            } else if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&item)) {
                const Lazy scope([&] { return detail::inFieldScope(sheetScope(), sheet->properties); });
                offerFields(search, sheet->properties, "Sheetname", scope);
            } else if (const auto* group = qicad::getIf<GroupItem>(&item)) {
                search.offer(ItemTextKind::Name, {}, group->name);
            } else if (const auto* alias = qicad::getIf<schematic::BusAliasItem>(&item)) {
                search.offer(ItemTextKind::Name, {}, alias->name);
            } else if (const auto* chain = qicad::getIf<schematic::NetChainItem>(&item)) {
                search.offer(ItemTextKind::Name, {}, chain->name);
            }
        }

        /// Offers the texts of `item`, of a board; a footprint's but its pads'.
        void offerItem(Search& search, const board::Item& item, const Environment& environment) {
            const auto boardScope = [&]() -> const Environment& {
                return environment;
            };
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            if (footprint != nullptr) {
                const Lazy scope([&] { return detail::footprintScope(*footprint, environment).value_or(environment); });
                offerFootprint(search, *footprint, environment, scope);
            } else if (const auto* text = qicad::getIf<board::TextItem>(&item)) {
                search.offer(ItemTextKind::Text, {}, shown(text->text.text, boardScope));
            } else if (const auto* group = qicad::getIf<GroupItem>(&item)) {
                search.offer(ItemTextKind::Name, {}, group->name);
            } else if (const auto* generated = qicad::getIf<board::GeneratedItem>(&item)) {
                search.offer(ItemTextKind::Name, {}, generated->name.value_or(""));
            } else {
                offerDrawn(search, item, boardScope);
            }
        }

        /// A query made ready to test items with.
        struct Asked {
            ItemQuery::Kind kind = ItemQuery::Kind::All;
            const TextFilter* text = nullptr;  ///< For a text: the query's own.
            modification::Test test;           ///< For an expression.
            std::vector<Asked> parts;
        };

        /// `query`, which must outlive it, made ready for items of `language`.
        Result<Asked> asked(const ItemQuery& query, const modification::Language& language) {
            Asked out;
            out.kind = query.kind;
            if (query.kind == ItemQuery::Kind::Text) {
                out.text = &query.text;
            } else if (query.kind == ItemQuery::Kind::Expression) {
                auto test = modification::compile(query.expression, language);
                if (!test) {
                    return std::unexpected(std::move(test.error()));
                }
                out.test = std::move(*test);
            }
            for (const ItemQuery& part : query.parts) {
                auto made = asked(part, language);
                if (!made) {
                    return made;
                }
                out.parts.push_back(std::move(*made));
            }
            return out;
        }

        /// Whether `query` or a part of it has an expression that `reads` accepts.
        template <class Reads>
        bool anyExpression(const ItemQuery& query, const Reads& reads) {
            return (query.kind == ItemQuery::Kind::Expression && reads(query.expression)) ||
                   std::ranges::any_of(query.parts, [&](const ItemQuery& part) { return anyExpression(part, reads); });
        }

        /// Whether `query` asks for text anywhere.
        bool asksText(const Asked& query) {
            return query.kind == ItemQuery::Kind::Text || std::ranges::any_of(query.parts, asksText);
        }

        /// What a query is tested on: an item, or something of one.
        struct Offered {
            const std::vector<ItemText>& texts;   ///< Its texts.
            const std::vector<ItemText>& owners;  ///< The texts of the item it is of, which count as its own.
            const modification::Subject& subject;
        };

        /// Whether `offered` passes `query`; `found` is then the first of its
        /// own texts that one of its parts looks for, if one does.
        bool passes(const Asked& query, const Offered& offered, const ItemText*& found, bool negated = false) {
            const auto each = [&](const Asked& part) {
                return passes(part, offered, found, negated);
            };
            switch (query.kind) {
                case ItemQuery::Kind::Text: {
                    const auto text = std::ranges::find_if(offered.texts, *query.text);
                    if (text != offered.texts.end()) {
                        if (!negated && found == nullptr) {
                            found = &*text;
                        }
                        return true;
                    }
                    return std::ranges::any_of(offered.owners, *query.text);
                }
                case ItemQuery::Kind::Expression: {
                    // One it cannot be worked out for, `number('abc')` say, is not true of it.
                    const auto holds = query.test(offered.subject);
                    return holds && *holds;
                }
                case ItemQuery::Kind::All:
                    return std::ranges::all_of(query.parts, each);
                case ItemQuery::Kind::Any:
                    return std::ranges::any_of(query.parts, each);
                case ItemQuery::Kind::None:
                    negated = !negated;
                    return std::ranges::none_of(query.parts, each);
            }
            return false;
        }

        /// Texts gathered from what offers them to a Search.
        class Gathered {
        public:
            template <class Offer>
            explicit Gathered(const Offer& offer) {
                const TextFilter keep = [this](const ItemText& text) {
                    texts.push_back(text);
                    return false;
                };
                Search search(keep);
                offer(search);
            }

            std::vector<ItemText> texts;
        };

        /// An item met on the way through a document.
        struct Met {
            const modification::Subject& subject;
            /// Offers its texts.
            std::function<void(Search& search)> offer;
            /// The fields of it that are items too, each with its text.
            std::vector<std::pair<const modification::Subject*, ItemText>> fields;
            /// The parts of it that are matches of their own, a sheet's pins and
            /// a footprint's pads, by their indices, each with its text.
            std::function<std::vector<std::pair<std::size_t, ItemText>>()> parts;
        };

        /// Tells `match` of the item `met` when it passes `query`, or when one
        /// of its fields does and `fields` says to look at those; and of each
        /// part of it that passes, with some text of its own looked for.
        template <class Match>
        void test(const Asked& query, bool wantsText, bool fields, const Met& met, const Match& match) {
            static const std::vector<ItemText> none;
            std::optional<Gathered> own;
            if (wantsText) {
                own.emplace(met.offer);
            }
            const std::vector<ItemText>& texts = own ? own->texts : none;
            const ItemText* found = nullptr;
            bool matched = passes(query, {texts, none, met.subject}, found);
            if (matched) {
                if (found != nullptr) {
                    match(std::nullopt, *found);
                } else {
                    if (!own) {
                        own.emplace(met.offer);
                    }
                    match(std::nullopt, own->texts.empty() ? ItemText{} : own->texts.front());
                }
            }
            for (const auto& [subject, text] : met.fields) {
                if (matched || !fields) {
                    break;
                }
                const std::vector<ItemText> its = {text};
                matched = passes(query, {its, texts, *subject}, found);
                if (matched) {
                    match(std::nullopt, text);
                }
            }
            if (!wantsText || !met.parts) {
                return;
            }
            for (const auto& [index, text] : met.parts()) {
                const std::vector<ItemText> its = {text};
                const ItemText* itsFound = nullptr;
                if (passes(query, {its, texts, met.subject}, itsFound) && itsFound != nullptr) {
                    match(index, text);
                }
            }
        }

        /// The nets of the hierarchy, when `needed`.
        Result<std::optional<schematic::Connectivity>> netsOf(const std::vector<detail::SchematicPage>& pages, const Environment& environment, bool needed) {
            if (!needed) {
                return std::nullopt;
            }
            auto made = detail::schematicConnectivity(pages, environment);
            if (!made) {
                return std::unexpected(std::move(made.error()));
            }
            return std::optional(std::move(*made));
        }

        /// Whether working `expression` out takes a schematic's nets.
        bool readsNets(const modification::Expression& expression) {
            return modification::calls(expression, "connectedNets") || modification::reads(expression, "net") || modification::reads(expression, "netClass");
        }

        /// Gives `visit` each item of `pages`, with its page and its index, as
        /// Schematic::modifyItems() has its predicate read it.
        template <class Visit>
        void visitItems(const std::vector<detail::SchematicPage>& pages, const Environment& environment, const std::optional<schematic::Connectivity>& nets,
                        const Visit& visit) {
            const std::string project = environment.projectPath ? environment.projectPath->stem().string() : std::string();
            const schematic::Connectivity* connectivity = nets ? &*nets : nullptr;
            for (std::size_t at = 0; at < pages.size(); ++at) {
                const detail::SchematicPage& page = pages[at];
                if (page.document == nullptr) {
                    continue;
                }
                const Environment sheetScope = detail::inSheetScope(environment, pages, at);
                const detail::SheetStatus status = detail::effectiveStatus(pages, at, environment, environment.variant);
                const auto& items = page.document->items();
                for (std::size_t index = 0; index < items.size(); ++index) {
                    const schematic::Item& item = items[index];
                    const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item);
                    const auto* label = qicad::getIf<schematic::TextItem>(&item);
                    const auto* sheet = qicad::getIf<schematic::SheetItem>(&item);
                    std::optional<Environment> scope;
                    std::unique_ptr<modification::Subject> use;
                    if (symbol != nullptr) {
                        scope = detail::inSymbolScope(sheetScope, *page.document, *symbol, page.sheet.path, status);
                        auto made = std::make_unique<schematic::SymbolUse>(*symbol, page.sheet.path, project, &*scope);
                        made->connectivity = connectivity;
                        made->item = index;
                        made->definition = page.document->librarySymbol(*symbol);
                        use = std::move(made);
                    } else {
                        if (label != nullptr && !label->properties.empty()) {
                            scope = detail::inFieldScope(sheetScope, label->properties);
                        } else if (sheet != nullptr) {
                            scope = detail::inFieldScope(sheetScope, sheet->properties);
                        }
                        auto made = std::make_unique<schematic::ItemUse>(item, index, page.sheet.path, scope ? &*scope : &sheetScope);
                        made->connectivity = connectivity;
                        made->document = page.document;
                        use = std::move(made);
                    }
                    Met met{*use, {}, {}, {}};
                    met.offer = [&](Search& search) {
                        offerItem(
                            search, item, page, environment, [&]() -> const Environment& { return sheetScope; },
                            [&]() -> const detail::SheetStatus& { return status; });
                    };
                    const std::vector<schematic::Property>* properties = symbol != nullptr                                                  ? &symbol->properties
                                                                         : label != nullptr && label->kind != schematic::TextKind::Text ? &label->properties
                                                                         : sheet != nullptr                                              ? &sheet->properties
                                                                                                                                         : nullptr;
                    const auto type = symbol != nullptr  ? schematic::ItemType::SymbolInstance
                                      : label != nullptr ? schematic::ItemType::Text
                                                         : schematic::ItemType::Sheet;
                    std::vector<schematic::FieldUse> fields;
                    if (properties != nullptr) {
                        fields.reserve(properties->size());
                        for (const auto& property : *properties) {
                            const auto& field = fields.emplace_back(property, type, use.get());
                            met.fields.emplace_back(&field, ItemText{ItemTextKind::Field, property.name, use->field(property.name)});
                        }
                    }
                    if (sheet != nullptr && !sheet->pins.empty()) {
                        met.parts = [&] {
                            std::vector<std::pair<std::size_t, ItemText>> pins;
                            for (std::size_t pin = 0; pin < sheet->pins.size(); ++pin) {
                                pins.emplace_back(pin, ItemText{ItemTextKind::PinName, {}, shown(sheet->pins[pin].text.text, [&]() -> const Environment& { return sheetScope; })});
                            }
                            return pins;
                        };
                    }
                    visit(page, index, met);
                }
            }
        }

        /// Gives `visit` each item of `board`, with its index, as
        /// Board::modifyItems() has its predicate read it.
        template <class Visit>
        void visitItems(const Board& board, const Environment& environment, const Visit& visit) {
            Environment shown = environment;
            shown.board = &board;
            for (std::size_t index = 0; index < board.items().size(); ++index) {
                const board::Item& item = board.items()[index];
                const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                std::optional<Environment> scope;
                std::unique_ptr<modification::Subject> use;
                if (footprint != nullptr) {
                    scope = detail::footprintScope(*footprint, shown);
                    use = std::make_unique<board::FootprintUse>(*footprint, scope ? &*scope : nullptr, environment.project);
                } else {
                    auto made = std::make_unique<board::ItemUse>(item, &shown, environment.project);
                    made->board = &board;
                    use = std::move(made);
                }
                Met met{*use, {}, {}, {}};
                met.offer = [&](Search& search) {
                    offerItem(search, item, shown);
                };
                std::vector<board::FootprintChildUse> fields;
                if (footprint != nullptr) {
                    const auto& children = footprint->footprint.items;
                    fields.reserve(children.size());
                    for (std::size_t child = 0; child < children.size(); ++child) {
                        if (board::footprintChildTypeName(children[child])) {
                            const auto& field = fields.emplace_back(*footprint, child, use.get(), &board);
                            const std::string_view name = nameOf(children[child]);
                            const std::string& text = board::attributesOfChild(children[child]).text.text;
                            met.fields.emplace_back(&field, ItemText{name.empty() ? ItemTextKind::Text : ItemTextKind::Field, std::string(name),
                                                                     scope ? scope->shownText(text) : text});
                        }
                    }
                    met.parts = [&] {
                        std::vector<std::pair<std::size_t, ItemText>> pads;
                        for (std::size_t child = 0; child < children.size(); ++child) {
                            const auto* pad = qicad::getIf<board::PadItem>(&children[child]);
                            if (pad != nullptr && pad->pinFunction && !pad->pinFunction->empty()) {
                                pads.emplace_back(child, ItemText{ItemTextKind::PinName, pad->number, *pad->pinFunction});
                            }
                        }
                        return pads;
                    };
                }
                visit(index, met);
            }
        }

        /// Counts the values of an expression.
        class Tally {
        public:
            Tally(const modification::Expression& expression, const modification::Language& language, bool fields)
                : _expression(&expression), _language(&language), _fields(fields) {}

            /// Counts the item `met`'s, and its fields' when those are looked at.
            void count(const Met& met) {
                count(met.subject);
                if (_fields) {
                    for (const auto& field : met.fields) {
                        count(*field.first);
                    }
                }
            }

            /// The values, in order of their text.
            [[nodiscard]] std::vector<ItemValue> values() const {
                std::vector<ItemValue> out;
                for (const auto& [text, count] : _counts) {
                    out.push_back({text, count});
                }
                return out;
            }

        private:
            void count(const modification::Subject& subject) {
                const auto value = modification::evaluate(*_expression, subject, *_language);
                if (!value || std::holds_alternative<modification::NullValue>(*value)) {
                    return;
                }
                if (std::string text = modification::textOf(*value); !text.empty()) {
                    ++_counts[std::move(text)];
                }
            }

            const modification::Expression* _expression;
            const modification::Language* _language;
            bool _fields;
            std::map<std::string, std::size_t> _counts;
        };

        /// How many items have each field, in order of its name.
        std::vector<ItemValue> counted(const std::map<std::string, std::size_t>& names) {
            std::vector<ItemValue> out;
            for (const auto& [name, count] : names) {
                out.push_back({name, count});
            }
            return out;
        }

    }  // namespace

    std::vector<schematic::TextMatch> Schematic::filterItems(const Environment& environment, const TextFilter& filter) const {
        std::vector<schematic::TextMatch> out;
        const auto pages = detail::schematicPages(*this, environment);
        for (std::size_t at = 0; at < pages.size(); ++at) {
            const detail::SchematicPage& page = pages[at];
            if (page.document == nullptr) {
                continue;
            }
            const Lazy sheetScope([&] { return detail::inSheetScope(environment, pages, at); });
            const Lazy status([&] { return detail::effectiveStatus(pages, at, environment, environment.variant); });
            const auto& items = page.document->items();
            for (std::size_t index = 0; index < items.size(); ++index) {
                const schematic::Item& item = items[index];
                Search search(filter);
                offerItem(search, item, page, environment, sheetScope, status);
                if (search.found()) {
                    out.push_back({page.sheet, index, std::nullopt, search.take()});
                }
                if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&item)) {
                    for (std::size_t pin = 0; pin < sheet->pins.size(); ++pin) {
                        Search pins(filter);
                        pins.offer(ItemTextKind::PinName, {}, shown(sheet->pins[pin].text.text, sheetScope));
                        if (pins.found()) {
                            out.push_back({page.sheet, index, pin, pins.take()});
                        }
                    }
                }
            }
        }
        return out;
    }

    std::vector<board::TextMatch> Board::filterItems(const Environment& environment, const TextFilter& filter) const {
        std::vector<board::TextMatch> out;
        for (std::size_t index = 0; index < items().size(); ++index) {
            const board::Item& item = items()[index];
            Search search(filter);
            offerItem(search, item, environment);
            if (search.found()) {
                out.push_back({index, std::nullopt, search.take()});
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            if (footprint == nullptr) {
                continue;
            }
            const auto& children = footprint->footprint.items;
            for (std::size_t child = 0; child < children.size(); ++child) {
                if (const auto* pad = qicad::getIf<board::PadItem>(&children[child])) {
                    Search pads(filter);
                    pads.offer(ItemTextKind::PinName, pad->number, pad->pinFunction.value_or(""));
                    if (pads.found()) {
                        out.push_back({index, child, pads.take()});
                    }
                }
            }
        }
        return out;
    }

    Result<std::vector<schematic::TextMatch>> Schematic::filterItems(const Environment& environment, const ItemQuery& query, bool fields) const {
        const auto ready = asked(query, schematic::itemLanguage());
        if (!ready) {
            return std::unexpected(ready.error());
        }
        const auto pages = detail::schematicPages(*this, environment);
        const auto nets = netsOf(pages, environment, anyExpression(query, readsNets));
        if (!nets) {
            return std::unexpected(nets.error());
        }
        const bool wantsText = asksText(*ready);
        std::vector<schematic::TextMatch> out;
        visitItems(pages, environment, *nets, [&](const detail::SchematicPage& page, std::size_t index, const Met& met) {
            test(*ready, wantsText, fields, met, [&](std::optional<std::size_t> child, const ItemText& text) { out.push_back({page.sheet, index, child, text}); });
        });
        return out;
    }

    Result<std::vector<board::TextMatch>> Board::filterItems(const Environment& environment, const ItemQuery& query, bool fields) const {
        const auto ready = asked(query, board::itemLanguage());
        if (!ready) {
            return std::unexpected(ready.error());
        }
        const bool wantsText = asksText(*ready);
        std::vector<board::TextMatch> out;
        visitItems(*this, environment, [&](std::size_t index, const Met& met) {
            test(*ready, wantsText, fields, met, [&](std::optional<std::size_t> child, const ItemText& text) { out.push_back({index, child, text}); });
        });
        return out;
    }

    Result<std::vector<ItemValue>> Schematic::itemValues(const Environment& environment, const modification::Expression& expression, bool fields) const {
        if (const auto type = modification::typeOf(expression, schematic::itemLanguage()); !type) {
            return std::unexpected(type.error());
        }
        const auto pages = detail::schematicPages(*this, environment);
        const auto nets = netsOf(pages, environment, readsNets(expression));
        if (!nets) {
            return std::unexpected(nets.error());
        }
        Tally tally(expression, schematic::itemLanguage(), fields);
        visitItems(pages, environment, *nets, [&](const detail::SchematicPage&, std::size_t, const Met& met) { tally.count(met); });
        return tally.values();
    }

    Result<std::vector<ItemValue>> Board::itemValues(const Environment& environment, const modification::Expression& expression, bool fields) const {
        if (const auto type = modification::typeOf(expression, board::itemLanguage()); !type) {
            return std::unexpected(type.error());
        }
        Tally tally(expression, board::itemLanguage(), fields);
        visitItems(*this, environment, [&](std::size_t, const Met& met) { tally.count(met); });
        return tally.values();
    }

    std::vector<ItemValue> Schematic::itemFieldNames(const Environment& environment) const {
        std::map<std::string, std::size_t> names;
        for (const auto& page : detail::schematicPages(*this, environment)) {
            if (page.document == nullptr) {
                continue;
            }
            for (const auto& item : page.document->items()) {
                const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item);
                const auto* label = qicad::getIf<schematic::TextItem>(&item);
                const auto* sheet = qicad::getIf<schematic::SheetItem>(&item);
                const auto* fields = symbol != nullptr  ? &symbol->properties
                                     : label != nullptr ? &label->properties
                                     : sheet != nullptr ? &sheet->properties
                                                        : nullptr;
                for (std::size_t n = 0; fields != nullptr && n < fields->size(); ++n) {
                    if (const auto& field = (*fields)[n]; !field.isPrivate && std::ranges::find(pageListFields, field.name) == std::end(pageListFields)) {
                        ++names[field.name];
                    }
                }
            }
        }
        return counted(names);
    }

    std::vector<ItemValue> Board::itemFieldNames() const {
        std::map<std::string, std::size_t> names;
        for (const auto& item : items()) {
            if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                std::set<std::string_view> its;
                for (const auto& child : footprint->footprint.items) {
                    if (const auto name = nameOf(child); !name.empty() && name != "ki_fp_filters" && its.insert(name).second) {
                        ++names[std::string(name)];
                    }
                }
            }
        }
        return counted(names);
    }

}  // namespace qicad
