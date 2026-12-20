/// @file
/// A board's settings by name: those of its file (`general`, `paper`,
/// `title_block`, `layers`, `setup` and its properties) and those of its
/// project.
#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/Settings.hpp"
#include "Detail/Unrecognized.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Settings.hpp"

namespace qicad {

    namespace {

        using detail::settings::DocumentSetting;
        using Entry = DocumentSetting<Board>;

        /// The groups of the project a board reads.
        constexpr std::array<std::string_view, 6> projectRoots = {"board", "net_settings", "text_variables", "pcbnew", "component_class_settings",
                                                                  "tuning_profiles"};

        SettingDescription described(std::string name, SettingType type, std::string unit, std::string description,
                                      std::optional<Json> defaultValue = std::nullopt, std::vector<std::string> choices = {}, std::string kind = {}) {
            return SettingDescription{std::move(name), {}, SettingFile::Board, type, std::move(unit), std::move(description), std::move(defaultValue),
                                      std::move(choices), {}, std::move(kind)};
        }

        template <class T>
        std::optional<Json> json(const std::optional<T>& value) {
            return value ? std::optional<Json>(Json(*value)) : std::nullopt;
        }

        template <class T>
        std::optional<T> from(const std::optional<Json>& value) {
            return value ? std::optional<T>(value->get<T>()) : std::nullopt;
        }

        std::optional<Json> json(const std::optional<Point2d>& value) {
            return value ? std::optional<Json>(Json::array({value->x(), value->y()})) : std::nullopt;
        }

        template <>
        std::optional<Point2d> from<Point2d>(const std::optional<Json>& value) {
            return value ? std::optional(Point2d((*value)[0].get<double>(), (*value)[1].get<double>())) : std::nullopt;
        }

        /// A member of `setup`.
        template <auto member>
        Entry setupMember(std::string name, SettingType type, std::string unit, std::string description, std::optional<Json> defaultValue = std::nullopt) {
            using T = typename std::remove_cvref_t<decltype(std::declval<board::Setup>().*member)>::value_type;
            return detail::settings::fixed<Board>(described("setup." + name, type, std::move(unit), std::move(description), std::move(defaultValue)),
                         [](const board::Content& c) { return c.setup ? json((*c.setup).*member) : std::nullopt; },
                         [](Mutable<Board>& m, const std::optional<Json>& value) -> Result<void> {
                             auto setup = m.document().setup().value_or(board::Setup{});
                             setup.*member = from<T>(value);
                             m.setSetup(std::move(setup));
                             return {};
                         });
        }

        /// A side of `tenting`, `covering` or `plugging` in `setup`.
        template <std::optional<board::ViaProtection> board::Setup::* group, std::optional<bool> board::ViaProtection::* side>
        Entry viaProtection(std::string name, std::string description) {
            return detail::settings::fixed<Board>(described("setup." + name, SettingType::Boolean, "", std::move(description)),
                         [](const board::Content& c) -> std::optional<Json> {
                             return c.setup && (*c.setup).*group ? json(*((*c.setup).*group).*side) : std::nullopt;
                         },
                         [](Mutable<Board>& m, const std::optional<Json>& value) -> Result<void> {
                             auto setup = m.document().setup().value_or(board::Setup{});
                             auto protection = (setup.*group).value_or(board::ViaProtection{});
                             protection.*side = from<bool>(value);
                             const bool empty = !protection.front && !protection.back && protection.extra.empty();
                             setup.*group = empty ? std::nullopt : std::optional(std::move(protection));
                             m.setSetup(std::move(setup));
                             return {};
                         });
        }

        /// A member of the stackup in `setup`, which only a board with a
        /// stackup has.
        template <auto member>
        Entry stackupMember(std::string name, SettingType type, std::string description) {
            using T = typename std::remove_cvref_t<decltype(std::declval<board::Stackup>().*member)>::value_type;
            return detail::settings::fixed<Board>(described("setup.stackup." + name, type, "", std::move(description)),
                         [](const board::Content& c) -> std::optional<Json> {
                             return c.setup && c.setup->stackup ? json((*c.setup->stackup).*member) : std::nullopt;
                         },
                         [](Mutable<Board>& m, const std::optional<Json>& value) -> Result<void> {
                             auto setup = m.document().setup().value_or(board::Setup{});
                             if (!setup.stackup) {
                                 return std::unexpected(Error{ErrorCode::InvalidArgument, "the board has no stackup to change"});
                             }
                             (*setup.stackup).*member = from<T>(value);
                             m.setSetup(std::move(setup));
                             return {};
                         });
        }

        constexpr std::array<std::pair<board::EdgeConnector, std::string_view>, 3> edgeConnectors = {
            {{board::EdgeConnector::No, "no"}, {board::EdgeConnector::Yes, "yes"}, {board::EdgeConnector::Bevelled, "bevelled"}}};

        using detail::settings::Keys;

        // --- the layer table ---------------------------------------------------------

        constexpr std::array<std::pair<board::LayerType, std::string_view>, 8> layerTypes = {{{board::LayerType::Signal, "signal"},
                                                                                              {board::LayerType::Power, "power"},
                                                                                              {board::LayerType::Mixed, "mixed"},
                                                                                              {board::LayerType::Jumper, "jumper"},
                                                                                              {board::LayerType::Auxiliary, "auxiliary"},
                                                                                              {board::LayerType::Front, "front"},
                                                                                              {board::LayerType::Back, "back"},
                                                                                              {board::LayerType::User, "user"}}};

        std::vector<Keys> layerNames(const board::Content& c) {
            std::vector<Keys> out;
            for (const auto& layer : c.layers) {
                out.push_back({layer.name});
            }
            return out;
        }

        /// A member of each layer of the layer table, by its canonical name.
        Entry layerMember(std::string member, SettingType type, std::string description, std::optional<Json> defaultValue,
                          std::function<std::optional<Json>(const board::LayerDefinition&)> get,
                          std::function<Result<void>(board::LayerDefinition&, const std::optional<Json>&)> set) {
            Entry out;
            out.description = described("layers.*." + member, type, "", std::move(description), std::move(defaultValue));
            out.get = [get](const board::Content& c, const Keys& keys) -> std::optional<Json> {
                const auto layer = std::ranges::find(c.layers, keys.front(), &board::LayerDefinition::name);
                return layer == c.layers.end() ? std::nullopt : get(*layer);
            };
            out.set = [set](Mutable<Board>& m, const Keys& keys, const std::optional<Json>& value) -> Result<void> {
                auto layers = m.document().layers();
                const auto layer = std::ranges::find(layers, keys.front(), &board::LayerDefinition::name);
                if (auto done = set(*layer, value); !done) {
                    return done;
                }
                m.setLayers(std::move(layers));
                return {};
            };
            out.instances = layerNames;
            return out;
        }

        void addLayerSettings(std::vector<Entry>& out) {
            const auto withChoices = [](Entry entry, std::vector<std::string> choices) {
                entry.description.choices = std::move(choices);
                entry.description.kind = "layer type";
                return entry;
            };
            std::vector<std::string> types;
            for (const auto& [type, word] : layerTypes) {
                types.emplace_back(word);
            }
            out.push_back(withChoices(layerMember(
                "type", SettingType::String, "The layer's type: signal, power, mixed or jumper for copper; user, front, back or auxiliary otherwise",
                std::nullopt,
                [](const board::LayerDefinition& layer) -> std::optional<Json> {
                    for (const auto& [type, word] : layerTypes) {
                        if (type == layer.type) {
                            return std::optional<Json>(std::string(word));
                        }
                    }
                    return std::nullopt;
                },
                [](board::LayerDefinition& layer, const std::optional<Json>& value) -> Result<void> {
                    if (!value) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("every layer has a type: give {} one", layer.name)});
                    }
                    const auto word = value->get<std::string>();
                    for (const auto& [type, name] : layerTypes) {
                        if (name == word) {
                            layer.type = type;
                            return {};
                        }
                    }
                    return std::unexpected(Error{ErrorCode::InvalidValue, std::format("'{}' is not a layer type: give signal, power, mixed, jumper, "
                                                                                      "auxiliary, front, back or user",
                                                                                      word)});
                }),
                types));
            out.push_back(layerMember(
                "name", SettingType::String, "The name the layer is shown by; without one, its canonical name", std::nullopt,
                [](const board::LayerDefinition& layer) { return layer.displayName ? std::optional<Json>(*layer.displayName) : std::nullopt; },
                [](board::LayerDefinition& layer, const std::optional<Json>& value) -> Result<void> {
                    // The file has room for one of a hidden mark and a name.
                    if (value && layer.hidden) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("{} is hidden, and a hidden layer cannot have a name: unset "
                                                                                             "layers.{}.hidden first",
                                                                                             layer.name, layer.name)});
                    }
                    layer.displayName = value ? std::optional(value->get<std::string>()) : std::nullopt;
                    return {};
                }));
            out.push_back(layerMember(
                "hidden", SettingType::Boolean, "Whether the layer is hidden (the legacy `hide` mark); a hidden layer has no name", false,
                [](const board::LayerDefinition& layer) { return layer.hidden ? std::optional<Json>(true) : std::nullopt; },
                [](board::LayerDefinition& layer, const std::optional<Json>& value) -> Result<void> {
                    if (value && value->get<bool>() && layer.displayName) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("{} has a name, and a named layer cannot be hidden: unset "
                                                                                             "layers.{}.name first",
                                                                                             layer.name, layer.name)});
                    }
                    layer.hidden = value && value->get<bool>();
                    return {};
                }));
        }

        // --- the stackup's layers --------------------------------------------------------

        constexpr std::array<std::pair<board::DielectricModel, std::string_view>, 2> dielectricModels = {
            {{board::DielectricModel::Constant, "constant"}, {board::DielectricModel::DjordjevicSarkar, "djordjevic_sarkar"}}};

        /// A member of a stackup section, its getter and setter.
        struct SectionMember {
            std::string name;
            SettingType type;
            std::string unit;
            std::string description;
            std::optional<Json> (*get)(const board::StackupSublayer&);
            Result<void> (*set)(board::StackupSublayer&, const std::optional<Json>&);
            std::vector<std::string> choices = {};
            std::string kind = {};
        };

        template <auto member>
        SectionMember section(std::string name, SettingType type, std::string unit, std::string description) {
            using T = typename std::remove_cvref_t<decltype(std::declval<board::StackupSublayer>().*member)>::value_type;
            return SectionMember{std::move(name), type, std::move(unit), std::move(description),
                                 [](const board::StackupSublayer& s) { return json(s.*member); },
                                 [](board::StackupSublayer& s, const std::optional<Json>& value) -> Result<void> {
                                     s.*member = from<T>(value);
                                     return {};
                                 }};
        }

        const std::vector<SectionMember>& sectionMembers() {
            static const std::vector<SectionMember> all = [] {
                using enum SettingType;
                using board::StackupSublayer;
                std::vector<SectionMember> out;
                out.push_back(section<&StackupSublayer::thickness>("thickness", Real, "mm", "Its thickness"));
                out.push_back(SectionMember{"thickness_locked", Boolean, "", "Whether its thickness is kept when the stackup is recalculated",
                                            [](const StackupSublayer& s) { return s.thicknessLocked ? std::optional<Json>(true) : std::nullopt; },
                                            [](StackupSublayer& s, const std::optional<Json>& value) -> Result<void> {
                                                s.thicknessLocked = value && value->get<bool>();
                                                return {};
                                            }});
                out.push_back(section<&StackupSublayer::material>("material", String, "", "Its material"));
                out.push_back(section<&StackupSublayer::color>("color", Colour, "", "Its colour: a colour name, or #RRGGBBAA"));
                out.push_back(section<&StackupSublayer::epsilonR>("epsilon_r", Real, "", "Its relative permittivity"));
                out.push_back(section<&StackupSublayer::lossTangent>("loss_tangent", Real, "", "Its loss tangent"));
                out.push_back(section<&StackupSublayer::specificationFrequency>("spec_frequency", Real, "Hz",
                                                                                "The frequency its permittivity and loss tangent are given at"));
                out.push_back(SectionMember{"dielectric_model", String, "", "How its permittivity varies with frequency: constant or djordjevic_sarkar",
                                            [](const StackupSublayer& s) -> std::optional<Json> {
                                                for (const auto& [model, word] : dielectricModels) {
                                                    if (s.dielectricModel == model) {
                                                        return std::optional<Json>(std::string(word));
                                                    }
                                                }
                                                return std::nullopt;
                                            },
                                            [](StackupSublayer& s, const std::optional<Json>& value) -> Result<void> {
                                                s.dielectricModel.reset();
                                                if (!value) {
                                                    return {};
                                                }
                                                const auto word = value->get<std::string>();
                                                for (const auto& [model, name] : dielectricModels) {
                                                    if (name == word) {
                                                        s.dielectricModel = model;
                                                        return {};
                                                    }
                                                }
                                                return std::unexpected(Error{
                                                    ErrorCode::InvalidValue, std::format("'{}' is not a dielectric model: give constant or djordjevic_sarkar", word)});
                                            },
                                            {"constant", "djordjevic_sarkar"},
                                            "dielectric model"});
                return out;
            }();
            return all;
        }

        const board::StackupLayer* stackupLayer(const board::Content& c, const std::string& name) {
            if (!c.setup || !c.setup->stackup) {
                return nullptr;
            }
            const auto& layers = c.setup->stackup->layers;
            const auto layer = std::ranges::find(layers, name, &board::StackupLayer::name);
            return layer == layers.end() ? nullptr : &*layer;
        }

        /// The section of a stackup layer `keys` name: the layer's own, or
        /// with a second key, its further section of that number (from 1).
        template <class L>
        auto* sectionOf(L& layer, const Keys& keys) {
            if (keys.size() == 1) {
                return &layer.properties;
            }
            return &layer.sublayers[std::stoul(keys[1]) - 1];
        }

        void addStackupLayerSettings(std::vector<Entry>& out) {
            Entry type;
            type.description = described("setup.stackup.layers.*.type", SettingType::String, "",
                                         "What the stackup layer is: copper, core, prepreg, Top Solder Mask, ...");
            type.get = [](const board::Content& c, const Keys& keys) -> std::optional<Json> {
                const auto* layer = stackupLayer(c, keys.front());
                return layer && layer->type ? std::optional<Json>(*layer->type) : std::nullopt;
            };
            type.set = [](Mutable<Board>& m, const Keys& keys, const std::optional<Json>& value) -> Result<void> {
                auto setup = *m.document().setup();
                auto& layers = setup.stackup->layers;
                std::ranges::find(layers, keys.front(), &board::StackupLayer::name)->type = value ? std::optional(value->get<std::string>()) : std::nullopt;
                m.setSetup(std::move(setup));
                return {};
            };
            type.instances = [](const board::Content& c) {
                std::vector<Keys> keys;
                if (c.setup && c.setup->stackup) {
                    for (const auto& layer : c.setup->stackup->layers) {
                        keys.push_back({layer.name});
                    }
                }
                return keys;
            };
            out.push_back(std::move(type));
            for (const bool further : {false, true}) {
                for (const SectionMember& member : sectionMembers()) {
                    Entry entry;
                    entry.description = described(std::format("setup.stackup.layers.*.{}{}", further ? "sections.*." : "", member.name), member.type, member.unit,
                                                  further ? std::format("{}, of a further section of a dielectric", member.description)
                                                          : std::format("{}, of the stackup layer", member.description),
                                                  std::nullopt, member.choices, member.kind);
                    entry.get = [get = member.get](const board::Content& c, const Keys& keys) -> std::optional<Json> {
                        const auto* layer = stackupLayer(c, keys.front());
                        return layer ? get(*sectionOf(*layer, keys)) : std::nullopt;
                    };
                    entry.set = [set = member.set](Mutable<Board>& m, const Keys& keys, const std::optional<Json>& value) -> Result<void> {
                        auto setup = *m.document().setup();
                        auto& layer = *std::ranges::find(setup.stackup->layers, keys.front(), &board::StackupLayer::name);
                        if (auto done = set(*sectionOf(layer, keys), value); !done) {
                            return done;
                        }
                        m.setSetup(std::move(setup));
                        return {};
                    };
                    entry.instances = [further](const board::Content& c) {
                        std::vector<Keys> keys;
                        if (c.setup && c.setup->stackup) {
                            for (const auto& layer : c.setup->stackup->layers) {
                                if (!further) {
                                    keys.push_back({layer.name});
                                }
                                for (std::size_t i = 0; further && i < layer.sublayers.size(); ++i) {
                                    keys.push_back({layer.name, std::to_string(i + 1)});
                                }
                            }
                        }
                        return keys;
                    };
                    out.push_back(std::move(entry));
                }
            }
        }

        // --- the board's properties ----------------------------------------------------

        void addProperties(std::vector<Entry>& out) {
            Entry entry;
            entry.description = described("property.*", SettingType::String, "", "A property of the board, for text variables");
            entry.get = [](const board::Content& c, const Keys& keys) -> std::optional<Json> {
                const auto found = std::ranges::find(c.properties, keys.front(), &board::Property::name);
                return found == c.properties.end() ? std::nullopt : std::optional<Json>(found->value);
            };
            entry.set = [](Mutable<Board>& m, const Keys& keys, const std::optional<Json>& value) -> Result<void> {
                auto properties = m.document().properties();
                const auto found = std::ranges::find(properties, keys.front(), &board::Property::name);
                if (!value) {
                    if (found != properties.end()) {
                        properties.erase(found);
                    }
                } else if (found == properties.end()) {
                    properties.push_back(board::Property{keys.front(), value->get<std::string>()});
                } else {
                    found->value = value->get<std::string>();
                }
                m.setProperties(std::move(properties));
                return {};
            };
            entry.instances = [](const board::Content& c) {
                std::vector<Keys> keys;
                for (const auto& each : c.properties) {
                    keys.push_back({each.name});
                }
                return keys;
            };
            entry.accepts = [](const board::Content&, const Keys& keys) { return !keys.front().empty(); };
            out.push_back(std::move(entry));
        }

        // --- forms of setup kept as they were read (pcbplotparams) ----------------------

        /// A member of a kept form: `(NAME VALUE)` with VALUE one atom.
        const sexpr::Atom* memberValue(const sexpr::Node& node) {
            if (!node.isList() || node.list().args.size() != 1 || !node.list().args.front().isAtom()) {
                return nullptr;
            }
            return &node.list().args.front().atom();
        }

        /// The forms of `setup` kept as read whose members are all `(NAME VALUE)`.
        std::vector<const sexpr::List*> keptForms(const board::Content& c) {
            std::vector<const sexpr::List*> out;
            if (!c.setup) {
                return out;
            }
            for (const auto& item : c.setup->extra) {
                const auto* kept = std::get_if<Unrecognized>(&item);
                if (!kept || !detail::nodeOf(*kept).isList()) {
                    continue;
                }
                const auto& list = detail::nodeOf(*kept).list();
                if (!list.args.empty() && std::ranges::all_of(list.args, [](const sexpr::Node& n) { return n.isComment() || memberValue(n); })) {
                    out.push_back(&list);
                }
            }
            return out;
        }

        const sexpr::List* keptForm(const board::Content& c, const std::string& name) {
            for (const auto* form : keptForms(c)) {
                if (form->head == name) {
                    return form;
                }
            }
            return nullptr;
        }

        const sexpr::Atom* keptMember(const board::Content& c, const Keys& keys) {
            if (const auto* form = keptForm(c, keys[0])) {
                for (const auto& node : form->args) {
                    if (node.isList() && node.list().head == keys[1]) {
                        return memberValue(node);
                    }
                }
            }
            return nullptr;
        }

        bool isBoolean(const sexpr::Atom& atom) {
            return !atom.quoted && (atom.value == "yes" || atom.value == "no" || atom.value == "true" || atom.value == "false");
        }

        /// The value of a kept atom: a Boolean or number as it reads, else its text.
        Json keptValue(const sexpr::Atom& atom) {
            if (isBoolean(atom)) {
                return atom.value == "yes" || atom.value == "true";
            }
            if (!atom.quoted) {
                if (auto number = parseSettingValue(SettingType::Real, atom.value); number && atom.value.find_first_of(".eE") == std::string::npos &&
                                                                                    atom.value.find_first_not_of("-0123456789") == std::string::npos) {
                    return std::stoll(atom.value);
                } else if (number && atom.value.find_first_not_of("-+.0123456789eE") == std::string::npos) {
                    return *number;
                }
            }
            return atom.value;
        }

        /// The atom for `value` in place of `old` (none for a new member): a
        /// Boolean spelled as before, `yes` or `no` if new; a string quoted as before.
        sexpr::Atom keptAtom(const Json& value, const sexpr::Atom* old) {
            if (value.is_boolean()) {
                const bool legacy = old && isBoolean(*old) && (old->value == "true" || old->value == "false");
                return sexpr::Atom::symbol(value.get<bool>() ? (legacy ? "true" : "yes") : (legacy ? "false" : "no"));
            }
            if (value.is_number()) {
                return sexpr::Atom::symbol(value.dump());
            }
            const auto text = value.get<std::string>();
            const bool plain = !text.empty() && text.find_first_of(" \t\r\n()\"\\") == std::string::npos;
            return old && !old->quoted && plain ? sexpr::Atom::symbol(text) : sexpr::Atom::string(text);
        }

        void addKeptForms(std::vector<Entry>& out) {
            Entry entry;
            entry.description = described("setup.*.*", SettingType::Value, "",
                                          "A member of a form of setup this library keeps without interpreting, such as pcbplotparams, the plot settings");
            entry.get = [](const board::Content& c, const Keys& keys) -> std::optional<Json> {
                const auto* atom = keptMember(c, keys);
                return atom ? std::optional(keptValue(*atom)) : std::nullopt;
            };
            entry.set = [](Mutable<Board>& m, const Keys& keys, const std::optional<Json>& value) -> Result<void> {
                auto setup = *m.document().setup();
                for (auto& item : setup.extra) {
                    auto* kept = std::get_if<Unrecognized>(&item);
                    if (!kept || !detail::nodeOf(*kept).isList() || detail::nodeOf(*kept).list().head != keys[0]) {
                        continue;
                    }
                    sexpr::List form = detail::nodeOf(*kept).list();
                    const auto member = std::ranges::find_if(form.args, [&](const sexpr::Node& n) { return n.isList() && n.list().head == keys[1]; });
                    if (!value) {
                        form.args.erase(member);
                    } else if (member == form.args.end()) {
                        sexpr::List added(keys[1]);
                        added.add(keptAtom(*value, nullptr));
                        form.args.emplace_back(std::move(added));
                    } else {
                        std::get<sexpr::List>(member->value).args.front() = keptAtom(*value, memberValue(*member));
                    }
                    item = detail::unrecognized(sexpr::Node(std::move(form)));
                    break;
                }
                m.setSetup(std::move(setup));
                return {};
            };
            entry.instances = [](const board::Content& c) {
                std::vector<Keys> keys;
                for (const auto* form : keptForms(c)) {
                    for (const auto& node : form->args) {
                        if (node.isList()) {
                            keys.push_back({form->head, node.list().head});
                        }
                    }
                }
                return keys;
            };
            // A new member of a kept form too, its name a keyword.
            entry.accepts = [](const board::Content& c, const Keys& keys) {
                return keptForm(c, keys[0]) && !keys[1].empty() && keys[1].find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos;
            };
            entry.typeFor = [](const board::Content& c, const Keys& keys) {
                const auto* atom = keptMember(c, keys);
                if (!atom) {
                    return SettingType::Value;
                }
                const Json value = keptValue(*atom);
                return value.is_boolean() ? SettingType::Boolean
                       : value.is_number_integer() ? SettingType::Integer
                       : value.is_number()         ? SettingType::Real
                                                   : SettingType::String;
            };
            out.push_back(std::move(entry));
        }

        const std::vector<Entry>& table() {
            static const std::vector<Entry> all = [] {
                using enum SettingType;
                using board::Setup;
                std::vector<Entry> out;
                out.push_back(detail::settings::fixed<Board>(described("general.thickness", Real, "mm", "The board's thickness"),
                                    [](const board::Content& c) { return c.generalSettings ? json(c.generalSettings->thickness) : std::nullopt; },
                                    [](Mutable<Board>& m, const std::optional<Json>& value) -> Result<void> {
                                        auto general = m.document().generalSettings().value_or(board::GeneralSettings{});
                                        general.thickness = from<double>(value);
                                        m.setGeneralSettings(std::move(general));
                                        return {};
                                    }));
                detail::settings::addPageSettings(out, SettingFile::Board);
                out.push_back(setupMember<&Setup::padToMaskClearance>("pad_to_mask_clearance", Real, "mm", "Mask expansion around pads"));
                out.push_back(setupMember<&Setup::solderMaskMinWidth>("solder_mask_min_width", Real, "mm", "The narrowest mask web kept", 0.0));
                out.push_back(setupMember<&Setup::solderMaskToCopperClearance>("solder_mask_to_copper_clearance", Real, "mm",
                                                                               "Mask aperture to other copper, for the bridge check"));
                out.push_back(setupMember<&Setup::padToPasteClearance>("pad_to_paste_clearance", Real, "mm", "Paste margin around pads"));
                out.push_back(setupMember<&Setup::padToPasteClearanceRatio>("pad_to_paste_clearance_ratio", Real, "", "Paste margin, as a ratio of pad size"));
                out.push_back(setupMember<&Setup::allowSoldermaskBridgesInFootprints>("allow_soldermask_bridges_in_footprints", Boolean, "",
                                                                                      "Whether mask may bridge pads of one footprint"));
                out.push_back(viaProtection<&Setup::tenting, &board::ViaProtection::front>("tenting.front", "Whether vias are tented on the front"));
                out.push_back(viaProtection<&Setup::tenting, &board::ViaProtection::back>("tenting.back", "Whether vias are tented on the back"));
                out.push_back(viaProtection<&Setup::covering, &board::ViaProtection::front>("covering.front", "Whether vias are covered on the front"));
                out.push_back(viaProtection<&Setup::covering, &board::ViaProtection::back>("covering.back", "Whether vias are covered on the back"));
                out.push_back(viaProtection<&Setup::plugging, &board::ViaProtection::front>("plugging.front", "Whether vias are plugged on the front"));
                out.push_back(viaProtection<&Setup::plugging, &board::ViaProtection::back>("plugging.back", "Whether vias are plugged on the back"));
                out.push_back(setupMember<&Setup::capping>("capping", Boolean, "", "Whether vias are capped"));
                out.push_back(setupMember<&Setup::filling>("filling", Boolean, "", "Whether vias are filled"));
                out.push_back(setupMember<&Setup::auxiliaryAxisOrigin>("aux_axis_origin", Point, "mm", "The drill and place file origin"));
                out.push_back(setupMember<&Setup::gridOrigin>("grid_origin", Point, "mm", "The grid origin"));
                out.push_back(stackupMember<&board::Stackup::copperFinish>("copper_finish", String, "The copper finish"));
                out.push_back(stackupMember<&board::Stackup::dielectricConstraints>("dielectric_constraints", Boolean,
                                                                                    "Whether dielectric thicknesses are kept when the stackup is recalculated"));
                out.push_back(detail::settings::fixed<Board>(described("setup.stackup.edge_connector", String, "", "Edge-connector fingers: no, yes or bevelled",
                                                                       std::nullopt, {"no", "yes", "bevelled"}, "edge connector"),
                                    [](const board::Content& c) -> std::optional<Json> {
                                        if (!c.setup || !c.setup->stackup || !c.setup->stackup->edgeConnector) {
                                            return std::nullopt;
                                        }
                                        for (const auto& [connector, word] : edgeConnectors) {
                                            if (connector == *c.setup->stackup->edgeConnector) {
                                                return std::optional<Json>(std::string(word));
                                            }
                                        }
                                        return std::nullopt;
                                    },
                                    [](Mutable<Board>& m, const std::optional<Json>& value) -> Result<void> {
                                        auto setup = m.document().setup().value_or(board::Setup{});
                                        if (!setup.stackup) {
                                            return std::unexpected(Error{ErrorCode::InvalidArgument, "the board has no stackup to change"});
                                        }
                                        setup.stackup->edgeConnector.reset();
                                        if (value) {
                                            const auto word = value->get<std::string>();
                                            for (const auto& [connector, name] : edgeConnectors) {
                                                if (name == word) {
                                                    setup.stackup->edgeConnector = connector;
                                                }
                                            }
                                            if (!setup.stackup->edgeConnector) {
                                                return std::unexpected(Error{ErrorCode::InvalidValue,
                                                                             "'" + word + "' is not an edge connector: give no, yes or bevelled"});
                                            }
                                        }
                                        m.setSetup(std::move(setup));
                                        return {};
                                    }));
                out.push_back(stackupMember<&board::Stackup::castellatedPads>("castellated_pads", Boolean, "Whether the board has castellated pads"));
                out.push_back(stackupMember<&board::Stackup::edgePlating>("edge_plating", Boolean, "Whether the board's edges are plated"));
                addStackupLayerSettings(out);
                addKeptForms(out);
                addLayerSettings(out);
                addProperties(out);
                return out;
            }();
            return all;
        }

    }  // namespace

    std::vector<SettingDescription> Board::settingDescriptions() {
        return detail::settings::descriptions<Board>(table(), projectRoots);
    }

    std::vector<Setting> Board::settings(const Project* project) const {
        return detail::settings::list<Board>(*this, table(), project, projectRoots);
    }

    Result<Setting> Board::setting(std::string_view name, const Project* project) const {
        return detail::settings::get<Board>(*this, table(), name, project, projectRoots);
    }

    Result<void> Board::setSetting(std::string_view name, const std::optional<Json>& value, Project* project) {
        return detail::settings::set<Board>(*this, table(), name, value, project, projectRoots);
    }

}  // namespace qicad
