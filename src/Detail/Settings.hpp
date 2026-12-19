/// @file
/// The engine behind Board::settings() and Schematic::settings(): the settings
/// a document stores itself, a table of them each with a getter and a setter,
/// and the project's, found by their path in the project's JSON.
#pragma once

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Settings.hpp"

namespace qicad::detail::settings {

    /// The keys a setting named by a pattern is for: what its `*` stand for, in order.
    using Keys = std::vector<std::string>;

    /// The members of `name`, split at each full stop.
    std::vector<std::string> split(std::string_view name);

    /// What the `*` and `#` of `pattern` stand for in `name`.  A pattern is as
    /// `layers.*.type`, a name as `layers.F.Cu.type`.  Each is the shortest that
    /// fits but the last; none when it does not fit, or a `#` is not a number.
    /// A key, unlike the rest, may hold `.`.
    std::optional<Keys> keysIn(std::string_view pattern, std::string_view name);

    /// Whether `key` numbers an entry of a list: 1, 2, ...
    bool isNumber(std::string_view key);

    /// `description` for `keys`: its name and path with them in place of its `*`.
    SettingDescription instance(SettingDescription description, const Keys& keys);

    /// A setting a document of type D stores itself, or with `*` in its name,
    /// one for each thing it has (each layer, say).
    template <class D>
    struct DocumentSetting {
        using Content = typename D::Content;

        SettingDescription description;
        /// The value stored for `keys`, if any.
        std::function<std::optional<Json>(const Content&, const Keys&)> get;
        /// Stores `value` (already checked to be of the setting's type) for
        /// `keys`, or removes it when there is none.
        std::function<Result<void>(Mutable<D>&, const Keys&, const std::optional<Json>&)> set;
        /// For a pattern, the keys of each thing there is a setting for.
        std::function<std::vector<Keys>(const Content&)> instances;
        /// For a pattern that takes keys it has no setting for yet (a new entry
        /// of a map), whether it takes `keys`; else only those of instances().
        std::function<bool(const Content&, const Keys&)> accepts;
        /// For a pattern whose settings' types differ, the type of that for `keys`.
        std::function<SettingType(const Content&, const Keys&)> typeFor;

        /// What the setting for `keys` is.
        [[nodiscard]] SettingDescription describe(const Content& content, const Keys& keys) const {
            SettingDescription out = instance(description, keys);
            if (typeFor) {
                out.type = typeFor(content, keys);
            }
            return out;
        }
    };

    /// A setting with no `*` in its name, from its getter and setter.
    template <class D>
    DocumentSetting<D> fixed(SettingDescription description, std::optional<Json> (*get)(const typename D::Content&),
                             Result<void> (*set)(Mutable<D>&, const std::optional<Json>&)) {
        return DocumentSetting<D>{std::move(description), [get](const typename D::Content& c, const Keys&) { return get(c); },
                                  [set](Mutable<D>& m, const Keys&, const std::optional<Json>& v) { return set(m, v); }, nullptr, nullptr, nullptr};
    }

    /// Fails unless `value` is of the type `description` says (no value is).
    Result<void> checkType(const SettingDescription& description, const std::optional<Json>& value);

    /// @name The project's settings
    /// @{

    /// Whether `name` is in one of the project's groups `roots`.
    bool inProject(std::string_view name, std::span<const std::string_view> roots);

    /// The project settings known in `roots`, patterns (`text_variables.*`) included.
    std::vector<SettingDescription> projectDescriptions(std::span<const std::string_view> roots);

    /// The settings in `roots` of `project` (none: as without one): every one
    /// known, one for each entry there is of every pattern, and every other
    /// value stored.
    std::vector<Setting> projectSettings(const Project* project, std::span<const std::string_view> roots);

    /// The setting `name`, in one of `roots`.  Fails with
    /// ErrorCode::InvalidArgument when there is no such setting.
    Result<Setting> projectSetting(std::string_view name, const Project* project, std::span<const std::string_view> roots);

    /// Sets the setting `name` of `project`, in one of `roots`, to `value`, or
    /// removes it, by one transaction.  Fails as projectSetting() does, when
    /// the value is not of the setting's type, and as reading the project
    /// strictly would with it, changing nothing.
    Result<void> setProjectSetting(std::string_view name, const std::optional<Json>& value, Project& project, std::span<const std::string_view> roots);
    /// @}

    /// @name What a document does with them
    /// @{

    Error noSetting(std::string_view name);

    /// A setting of the document's own: its entry, and the keys `name` gives it.
    template <class D>
    struct Own {
        const DocumentSetting<D>* entry = nullptr;
        Keys keys;
    };

    /// The setting of `document` that `name` is, if it is one.
    template <class D>
    std::optional<Own<D>> find(const D& document, std::span<const DocumentSetting<D>> table, std::string_view name) {
        for (const auto& each : table) {
            if (!each.instances) {
                if (each.description.name == name) {
                    return Own<D>{&each, {}};
                }
                continue;
            }
            if (auto keys = keysIn(each.description.name, name);
                keys && (each.accepts ? each.accepts(document.content(), *keys) : std::ranges::contains(each.instances(document.content()), *keys))) {
                return Own<D>{&each, std::move(*keys)};
            }
        }
        return std::nullopt;
    }

    /// Every setting of `document`, then those of `project`.
    template <class D>
    std::vector<Setting> list(const D& document, std::span<const DocumentSetting<D>> table, const Project* project,
                              std::span<const std::string_view> roots) {
        std::vector<Setting> out;
        for (const auto& each : table) {
            if (!each.instances) {
                out.push_back(Setting{each.describe(document.content(), {}), each.get(document.content(), {})});
                continue;
            }
            for (const Keys& keys : each.instances(document.content())) {
                out.push_back(Setting{each.describe(document.content(), keys), each.get(document.content(), keys)});
            }
        }
        auto theirs = projectSettings(project, roots);
        out.insert(out.end(), std::make_move_iterator(theirs.begin()), std::make_move_iterator(theirs.end()));
        return out;
    }

    /// The settings a document of type D has, its own as `table` describes them.
    template <class D>
    std::vector<SettingDescription> descriptions(std::span<const DocumentSetting<D>> table, std::span<const std::string_view> roots) {
        std::vector<SettingDescription> out;
        for (const auto& each : table) {
            SettingDescription description = each.description;
            description.path = split(description.name);
            out.push_back(std::move(description));
        }
        for (auto& each : projectDescriptions(roots)) {
            out.push_back(std::move(each));
        }
        return out;
    }

    /// The setting `name` of `document`, or of `project`.
    template <class D>
    Result<Setting> get(const D& document, std::span<const DocumentSetting<D>> table, std::string_view name, const Project* project,
                        std::span<const std::string_view> roots) {
        if (const auto own = find(document, table, name)) {
            return Setting{own->entry->describe(document.content(), own->keys), own->entry->get(document.content(), own->keys)};
        }
        if (inProject(name, roots)) {
            return projectSetting(name, project, roots);
        }
        return std::unexpected(noSetting(name));
    }

    /// Sets the setting `name` of `document`, or of `project`, to `given`; none removes it.
    template <class D>
    Result<void> set(D& document, std::span<const DocumentSetting<D>> table, std::string_view name, const std::optional<Json>& given, Project* project,
                     std::span<const std::string_view> roots) {
        if (const auto own = find(document, table, name)) {
            const SettingDescription description = own->entry->describe(document.content(), own->keys);
            const auto value = storedChoice(description, given);
            if (auto checked = checkType(description, value); !checked) {
                return checked;
            }
            if (own->entry->get(document.content(), own->keys) == value) {
                return {};
            }
            return document.transaction(std::format("Set {}", name), [&](Mutable<D>& m) { return own->entry->set(m, own->keys, value); });
        }
        if (!inProject(name, roots)) {
            return std::unexpected(noSetting(name));
        }
        if (!project) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("'{}' is a setting of the project, and there is none", name)});
        }
        return setProjectSetting(name, given, *project, roots);
    }
    /// @}

    /// @name Changing only the forms that hold settings
    /// @{

    /// A list directly inside the root list of an S-expression document.
    struct TopLevelForm {
        std::string head;
        std::size_t begin = 0;      ///< Its `(`.
        std::size_t end = 0;        ///< Just after its `)`.
        std::size_t lineStart = 0;  ///< Where the blanks before it on its line begin (`begin` if anything else is).
    };

    /// The lists directly inside the root list `root` of `text`, in order.
    /// Fails with ErrorCode::InvalidSyntax when the text is not one such list.
    Result<std::vector<TopLevelForm>> topLevelForms(std::string_view text, std::string_view root);

    /// `(ROOT FORM...)`: the root list of `text` with only the forms in it headed
    /// by one of `heads`, as they are written there.
    Result<std::string> withOnly(std::string_view text, std::string_view root, std::span<const std::string_view> heads);

    /// `original` with each form headed by one of `changed` replaced by the
    /// one `written` has, added where `order` (the order the forms are written
    /// in) puts it, or removed, as `written` has it; every other byte as it is.
    /// Fails with ErrorCode::ConversionRefused when the two do not declare one
    /// `version`.
    Result<std::string> splice(std::string_view original, std::string_view written, std::string_view root, std::span<const std::string_view> order,
                               std::span<const std::string_view> changed);
    /// @}

    /// @name Settings boards and schematics share
    /// @{

    /// `paper` as the file has it: `A4`, `A3 portrait`, `User 200 150`.
    std::optional<Json> paperText(const std::optional<PageSetup>& page);

    /// The page `value` describes, as paperText() writes it; none for none.
    Result<std::optional<PageSetup>> parsePaper(const std::optional<Json>& value);

    /// `block`, or none if it holds nothing.
    std::optional<TitleBlock> unlessEmpty(TitleBlock block);

    /// The setting `paper`, in a file of type `file`.
    template <class D>
    DocumentSetting<D> paperSetting(SettingFile file) {
        return fixed<D>(
            SettingDescription{"paper", {}, file, SettingType::String, "",
                               "The paper: a named size such as A4 or USLetter, or User and its width and height in mm, then portrait if it is", std::nullopt, {}, {}},
            +[](const typename D::Content& c) { return paperText(c.pageSetup); },
            +[](Mutable<D>& m, const std::optional<Json>& value) -> Result<void> {
                auto page = parsePaper(value);
                if (!page) {
                    return std::unexpected(page.error());
                }
                m.setPageSetup(std::move(*page));
                return {};
            });
    }

    /// The setting of the title block's member `name`, in a file of type `file`.
    template <class D, std::optional<std::string> TitleBlock::* member>
    DocumentSetting<D> titleBlockSetting(std::string name, std::string description, SettingFile file) {
        return fixed<D>(
            SettingDescription{std::move(name), {}, file, SettingType::String, "", std::move(description), std::nullopt, {}, {}},
            +[](const typename D::Content& c) -> std::optional<Json> {
                return c.titleBlock && (*c.titleBlock).*member ? std::optional<Json>(*((*c.titleBlock).*member)) : std::nullopt;
            },
            +[](Mutable<D>& m, const std::optional<Json>& value) -> Result<void> {
                TitleBlock block = m.document().content().titleBlock.value_or(TitleBlock{});
                block.*member = value ? std::optional(value->template get<std::string>()) : std::nullopt;
                m.setTitleBlock(unlessEmpty(std::move(block)));
                return {};
            });
    }

    /// The settings of the title block's comments, in a file of type `file`.
    template <class D, std::int64_t index>
    DocumentSetting<D> titleBlockComment(SettingFile file) {
        return fixed<D>(
            SettingDescription{std::format("title_block.comment{}", index), {}, file, SettingType::String, "",
                               std::format("Comment {} in the title block", index), std::nullopt, {}, {}},
            +[](const typename D::Content& c) -> std::optional<Json> {
                if (!c.titleBlock) {
                    return std::nullopt;
                }
                const auto found = c.titleBlock->comments.find(index);
                return found == c.titleBlock->comments.end() ? std::nullopt : std::optional<Json>(found->second);
            },
            +[](Mutable<D>& m, const std::optional<Json>& value) -> Result<void> {
                TitleBlock block = m.document().content().titleBlock.value_or(TitleBlock{});
                if (value) {
                    block.comments[index] = value->template get<std::string>();
                } else {
                    block.comments.erase(index);
                }
                m.setTitleBlock(unlessEmpty(std::move(block)));
                return {};
            });
    }

    /// The paper and title block of D, as the file of type `file` has them.
    template <class D>
    void addPageSettings(std::vector<DocumentSetting<D>>& table, SettingFile file) {
        table.push_back(paperSetting<D>(file));
        table.push_back(titleBlockSetting<D, &TitleBlock::title>("title_block.title", "The title in the title block", file));
        table.push_back(titleBlockSetting<D, &TitleBlock::date>("title_block.date", "The date in the title block", file));
        table.push_back(titleBlockSetting<D, &TitleBlock::revision>("title_block.rev", "The revision in the title block", file));
        table.push_back(titleBlockSetting<D, &TitleBlock::company>("title_block.company", "The company in the title block", file));
        [&]<std::int64_t... i>(std::integer_sequence<std::int64_t, i...>) {
            (table.push_back(titleBlockComment<D, i + 1>(file)), ...);
        }(std::make_integer_sequence<std::int64_t, 9>());
    }
    /// @}

}  // namespace qicad::detail::settings
