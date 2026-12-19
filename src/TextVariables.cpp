/// @file
/// Expanding the variables in text.
#include "Detail/BoardText.hpp"
#include "Detail/Calculator.hpp"
#include "Detail/DrillTotals.hpp"
#include "Detail/Repository.hpp"
#include "Detail/SchematicText.hpp"
#include "Detail/SExpression.hpp"
#include "Detail/Unrecognized.hpp"
#include "Detail/FootprintVariables.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/BoardMetadata.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace qicad {

    namespace {

        /// How many cross-references deep the current expansion is.
        thread_local int crossReferenceDepth = 0;

        /// The cross-references being resolved further up the stack, by
        /// footprint and member.
        thread_local std::set<std::pair<const board::FootprintInstanceItem*, std::string>> resolvingCrossReferences;

        bool equalIgnoringCase(std::string_view a, std::string_view b) {
            const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
            return a.size() == b.size() && std::ranges::equal(a, b, {}, lower, lower);
        }

        /// The directory whose repository the board's text reports: the
        /// project's, else the board's.
        std::optional<std::filesystem::path> repositoryDirectory(const Environment& environment) {
            if (environment.projectPath) {
                return environment.projectPath->parent_path();
            }
            if (environment.boardPath) {
                return environment.boardPath->parent_path();
            }
            if (environment.schematicPath) {
                return environment.schematicPath->parent_path();
            }
            return std::nullopt;
        }

        /// The description of the board's variant `name`, matched without
        /// regard to case, from its `(variants (variant (name ...)
        /// [(description ...)]) ...)`; empty when it gives none.
        std::string variantDescription(const Board& board, const std::string& name) {
            for (const board::Item& item : board.items()) {
                const auto* kept = qicad::getIf<Unrecognized>(&item);
                if (!kept || kept->name() != "variants") {
                    continue;
                }
                const sexpr::Node& variants = detail::UnrecognizedAccess::node(*kept);
                for (const sexpr::Node& variant : variants.list().args) {
                    if (!variant.isList() || variant.list().head != "variant") {
                        continue;
                    }
                    std::optional<std::string> variantName;
                    std::string description;
                    for (const sexpr::Node& member : variant.list().args) {
                        if (!member.isList() || member.list().args.size() != 1 || !member.list().args[0].isAtom()) {
                            continue;
                        }
                        if (member.list().head == "name") {
                            variantName = member.list().args[0].atom().value;
                        } else if (member.list().head == "description") {
                            description = member.list().args[0].atom().value;
                        }
                    }
                    if (variantName && equalIgnoringCase(*variantName, name)) {
                        return description;
                    }
                }
            }
            return {};
        }

        /// The value of `name` among the built-in names any document
        /// supplies: `PROJECTNAME`, the current date and time, and the
        /// version-control hashes; each is worked out only when asked for.
        std::optional<std::string> commonBuiltIn(const Environment& environment, const std::string& name) {
            if (name == "PROJECTNAME") {
                return environment.projectPath ? std::optional(environment.projectPath->stem().string()) : std::nullopt;
            }
            if (name == "CURRENT_DATE" || name == "CURRENT_TIME_HH_MM_SS" || name == "CURRENT_TIME_LOCALE") {
                if (auto* inputs = detail::RecordingTextInputs::current()) {
                    inputs->changesByItself = true;
                }
                const std::time_t now = std::time(nullptr);
                std::tm local{};
#ifdef _WIN32
                localtime_s(&local, &now);
#else
                localtime_r(&now, &local);
#endif
                const char* pattern = name == "CURRENT_DATE" ? "%Y-%m-%d" : name == "CURRENT_TIME_HH_MM_SS" ? "%Hh%Mm%Ss" : "%X";
                char buffer[128];
                return std::string(buffer, std::strftime(buffer, sizeof buffer, pattern, &local));
            }
            if (name == "VCSHASH" || name == "VCSSHORTHASH") {
                if (auto* inputs = detail::RecordingTextInputs::current()) {
                    inputs->changesByItself = true;
                }
                const auto directory = repositoryDirectory(environment);
                const auto repository = directory ? detail::Repository::open(*directory) : nullptr;
                const std::optional<std::string> hash = repository ? repository->headId() : std::nullopt;
                if (!hash) {
                    return "no hash";
                }
                return name == "VCSHASH" ? *hash : hash->substr(0, 8);
            }
            return std::nullopt;
        }

        /// The value of `name` among those the board itself supplies (see the
        /// PCB format's board-context text variables), less the title
        /// block's; each is worked out only when asked for.
        std::optional<std::string> boardBuiltIn(const Board& board, const Environment& environment, const std::string& name) {
            if (name == "FILENAME" || name == "FILEPATH") {
                if (!environment.boardPath) {
                    return std::nullopt;
                }
                return name == "FILENAME" ? environment.boardPath->filename().string() : environment.boardPath->string();
            }
            if (name == "VARIANT") {
                return environment.variant.value_or("");
            }
            if (name == "VARIANT_DESC") {
                if (auto* inputs = detail::RecordingTextInputs::current()) {
                    inputs->variants = true;
                }
                return environment.variant ? variantDescription(board, *environment.variant) : std::string{};
            }
            if (name == "DRILL_OPERATIONS" || name == "DRILL_SITES" || name == "DRILL_GROUPS") {
                if (auto* inputs = detail::RecordingTextInputs::current()) {
                    inputs->drills = true;
                }
                const detail::DrillTotals totals = detail::drillTotals(board.content());
                return std::to_string(name == "DRILL_OPERATIONS" ? totals.operations : name == "DRILL_SITES" ? totals.sites : totals.groups);
            }
            return commonBuiltIn(environment, name);
        }

        /// A run of text-pass output; literal runs came from `\${...}` or
        /// `\@{...}` and are not environment-expanded.
        struct Piece {
            std::string text;
            bool literal = false;
        };

        void append(std::vector<Piece>& pieces, std::string_view text, bool literal) {
            if (text.empty()) {
                return;
            }
            if (!pieces.empty() && pieces.back().literal == literal) {
                pieces.back().text += text;
            } else {
                pieces.push_back({std::string(text), literal});
            }
        }

        /// The index of the `}` matching the `{` just before `start`, counting
        /// nested braces, or npos.
        std::size_t matchingBrace(std::string_view text, std::size_t start) {
            int depth = 1;
            for (std::size_t i = start; i < text.size(); ++i) {
                if (text[i] == '{') {
                    ++depth;
                } else if (text[i] == '}' && --depth == 0) {
                    return i;
                }
            }
            return std::string_view::npos;
        }

        /// The text-variable sources, searched in order: resolvers, or maps.
        using Source = std::variant<const TextResolver*, const StringMap*>;
        using Sources = std::vector<Source>;

        std::optional<std::string> lookUpText(const Sources& sources, const std::string& name) {
            for (const Source& source : sources) {
                if (const auto* resolver = std::get_if<const TextResolver*>(&source)) {
                    if (auto value = (**resolver)(name)) {
                        return value;
                    }
                } else if (const StringMap* variables = std::get<const StringMap*>(source)) {
                    if (auto found = variables->find(name); found != variables->end()) {
                        return found->second;
                    }
                }
            }
            return std::nullopt;
        }

        StringMap titleBlockVariables(const std::optional<TitleBlock>& titleBlock) {
            StringMap variables;
            if (!titleBlock) {
                return variables;
            }
            const auto add = [&](const char* name, const std::optional<std::string>& value) {
                if (value) {
                    variables[name] = *value;
                }
            };
            add("TITLE", titleBlock->title);
            add("ISSUE_DATE", titleBlock->date);
            add("REVISION", titleBlock->revision);
            add("COMPANY", titleBlock->company);
            for (const auto& [index, text] : titleBlock->comments) {
                variables["COMMENT" + std::to_string(index)] = text;
            }
            return variables;
        }

        std::string flatten(const std::vector<Piece>& pieces) {
            std::string out;
            for (const Piece& piece : pieces) {
                out += piece.text;
            }
            return out;
        }

        void expandText(std::string_view text, const Sources& sources, int depth, std::vector<Piece>& out, const detail::CalculatorContext* calculator) {
            std::size_t i = 0;
            while (i < text.size()) {
                const bool escaped = text[i] == '\\' && i + 2 < text.size() && (text[i + 1] == '$' || text[i + 1] == '@') && text[i + 2] == '{';
                if (escaped) {
                    const std::size_t end = matchingBrace(text, i + 3);
                    if (end != std::string_view::npos) {
                        append(out, text.substr(i + 1, end - i), true);
                        i = end + 1;
                        continue;
                    }
                }
                if (calculator && text[i] == '@' && i + 1 < text.size() && text[i + 1] == '{') {
                    const std::size_t end = matchingBrace(text, i + 2);
                    if (end != std::string_view::npos) {
                        // A calculation may read the clock or the repository.
                        if (auto* inputs = detail::RecordingTextInputs::current()) {
                            inputs->changesByItself = true;
                        }
                        // Its references expanded, then calculated; one that
                        // fails is shown as it is.
                        std::vector<Piece> body;
                        expandText(text.substr(i + 2, end - i - 2), sources, depth, body, calculator);
                        const std::string expression = flatten(body);
                        if (auto value = detail::calculate(expression, *calculator)) {
                            append(out, *value, false);
                        } else {
                            append(out, "@{" + expression + "}", false);
                        }
                        i = end + 1;
                        continue;
                    }
                }
                if (text[i] == '$' && i + 1 < text.size() && text[i + 1] == '{') {
                    const std::size_t end = matchingBrace(text, i + 2);
                    if (end != std::string_view::npos) {
                        std::vector<Piece> body;
                        expandText(text.substr(i + 2, end - i - 2), sources, depth, body, calculator);
                        const std::string name = flatten(body);
                        if (auto value = lookUpText(sources, name)) {
                            if (depth > 0) {
                                expandText(*value, sources, depth - 1, out, calculator);
                            } else {
                                append(out, *value, false);
                            }
                        } else {
                            append(out, "${" + name + "}", false);
                        }
                        i = end + 1;
                        continue;
                    }
                }
                append(out, text.substr(i, 1), false);
                ++i;
            }
        }

        std::optional<std::string> lookUpEnvironment(const Sources& sources, const Environment& environment, const std::string& name) {
            if (auto value = lookUpText(sources, name)) {
                return value;
            }
            if (auto found = environment.environmentVariables.find(name); found != environment.environmentVariables.end()) {
                return found->second;
            }
            if (environment.useProcessEnvironment) {
                if (const char* value = std::getenv(name.c_str())) {
                    return std::string(value);
                }
            }
            return std::nullopt;
        }

        bool isNameCharacter(char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        }

        std::string expandEnvironment(std::string_view text, const Sources& sources, const Environment& environment, std::set<std::string>& expanding) {
            std::string out;
            std::size_t i = 0;
            while (i < text.size()) {
                std::size_t nameStart = 0;
                std::size_t nameEnd = std::string_view::npos;
                std::size_t referenceEnd = 0;
#ifdef _WIN32
                const bool windowsForm = text[i] == '%';
#else
                const bool windowsForm = false;
#endif
                if (text[i] == '$' && i + 1 < text.size() && (text[i + 1] == '{' || text[i + 1] == '(')) {
                    nameStart = i + 2;
                    nameEnd = text.find(text[i + 1] == '{' ? '}' : ')', nameStart);
                    referenceEnd = nameEnd + 1;
                } else if (text[i] == '$') {
                    nameStart = i + 1;
                    std::size_t j = nameStart;
                    while (j < text.size() && isNameCharacter(text[j])) {
                        ++j;
                    }
                    if (j > nameStart) {
                        nameEnd = j;
                        referenceEnd = j;
                    }
                } else if (windowsForm) {
                    nameStart = i + 1;
                    nameEnd = text.find('%', nameStart);
                    referenceEnd = nameEnd + 1;
                }
                if (nameEnd == std::string_view::npos || nameEnd == nameStart) {
                    out += text[i];
                    ++i;
                    continue;
                }
                const std::string name(text.substr(nameStart, nameEnd - nameStart));
                auto value = expanding.contains(name) ? std::nullopt : lookUpEnvironment(sources, environment, name);
                if (value) {
                    expanding.insert(name);
                    out += expandEnvironment(*value, sources, environment, expanding);
                    expanding.erase(name);
                } else {
                    out += text.substr(i, referenceEnd - i);
                }
                i = referenceEnd;
            }
            return out;
        }

        std::string expand(std::string_view text, const Environment& environment, const Sources& documentSources,
                           const detail::CalculatorContext* calculator = nullptr) {
            Sources sources;
            for (const TextResolver& resolver : environment.textResolvers) {
                sources.push_back(&resolver);
            }
            for (const StringMap& variables : environment.textVariables) {
                sources.push_back(&variables);
            }
            sources.insert(sources.end(), documentSources.begin(), documentSources.end());
            std::vector<Piece> pieces;
            expandText(text, sources, environment.textVariableDepth, pieces, calculator);
            if (!environment.expandEnvironmentVariables) {
                return flatten(pieces);
            }
            std::string out;
            for (const Piece& piece : pieces) {
                if (piece.literal) {
                    out += piece.text;
                } else {
                    std::set<std::string> expanding;
                    out += expandEnvironment(piece.text, sources, environment, expanding);
                }
            }
            return out;
        }

        /// The context `@{...}` is calculated in for a document shown in
        /// `environment`: the repository is opened only if a version-control
        /// function asks.  Without a project or document path, the working
        /// directory is the context.
        class DocumentCalculator {
        public:
            explicit DocumentCalculator(const Environment& environment) : _directory(directoryOf(environment)) {}
            DocumentCalculator(const DocumentCalculator&) = delete;
            DocumentCalculator& operator=(const DocumentCalculator&) = delete;

        private:
            static std::optional<std::filesystem::path> directoryOf(const Environment& environment) {
                if (auto directory = repositoryDirectory(environment)) {
                    return directory;
                }
                std::error_code noDirectory;
                std::filesystem::path working = std::filesystem::current_path(noDirectory);
                return noDirectory ? std::nullopt : std::optional(std::move(working));
            }

            std::optional<std::filesystem::path> _directory;
            mutable std::optional<std::unique_ptr<detail::Repository>> _repository;

        public:
            // After the members it reads, so built after them.
            const detail::CalculatorContext context{
                [this]() -> const detail::Repository* {
                    if (!_repository) {
                        _repository = _directory ? detail::Repository::open(*_directory) : nullptr;
                    }
                    return _repository->get();
                },
                _directory.value_or(std::filesystem::path{}),
            };
        };

    }  // namespace

    std::string detail::projectShownText(std::string_view text, const Environment& environment) {
        if (text.find('{') == std::string_view::npos) {
            return std::string(text);
        }
        const TextResolver builtIns = [&](const std::string& name) { return commonBuiltIn(environment, name); };
        Sources sources{&builtIns};
        if (environment.project && environment.project->textVariables()) {
            sources.push_back(&*environment.project->textVariables());
        }
        return expand(text, environment, sources);
    }

    std::string Project::expandTextVariables(std::string_view text, const Environment& environment) const {
        Sources sources;
        if (textVariables()) {
            sources.push_back(&*textVariables());
        }
        return expand(text, environment, sources);
    }

    std::string Board::expandTextVariables(std::string_view text, const Environment& environment) const {
        const StringMap titleBlockValues = titleBlockVariables(titleBlock());
        StringMap legacyProperties;
        for (const board::Property& property : properties()) {
            legacyProperties.emplace(property.name, property.value);
        }
        // A name that gets as far as these depends on them, found or not, if it
        // would be found were they to come to hold it.
        const TextResolver titleBlockLookup = [&](const std::string& name) -> std::optional<std::string> {
            if (auto* inputs = detail::RecordingTextInputs::current(); inputs && (name == "TITLE" || name == "ISSUE_DATE" || name == "REVISION" || name == "COMPANY" || name.starts_with("COMMENT"))) {
                inputs->titleBlock = true;
            }
            const auto found = titleBlockValues.find(name);
            return found == titleBlockValues.end() ? std::nullopt : std::optional(found->second);
        };
        const TextResolver propertyLookup = [&](const std::string& name) -> std::optional<std::string> {
            if (auto* inputs = detail::RecordingTextInputs::current()) {
                inputs->properties = true;
            }
            const auto found = legacyProperties.find(name);
            return found == legacyProperties.end() ? std::nullopt : std::optional(found->second);
        };
        // `${TARGET:MEMBER}`: MEMBER of the footprint whose UUID is TARGET,
        // else of the first whose reference is TARGET without regard to case.
        const TextResolver crossReference = [&](const std::string& name) -> std::optional<std::string> {
            const std::size_t colon = name.find(':');
            if (colon == std::string::npos || crossReferenceDepth >= std::max(environment.textVariableDepth, 0) + 1) {
                return std::nullopt;
            }
            const std::string target = name.substr(0, colon);
            const std::string member = name.substr(colon + 1);
            if (auto* inputs = detail::RecordingTextInputs::current()) {
                std::string lowered = target;
                std::ranges::transform(lowered, lowered.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
                inputs->crossReferences.insert(std::move(lowered));
            }
            // Shown in place of a reference that names no footprint, or no
            // member of it: by UUID, the footprint's reference stands for TARGET.
            std::string shownTarget = target;
            const auto unresolved = [&] { return "<Unresolved: " + shownTarget + ":" + member + ">"; };
            const board::FootprintInstanceItem* footprint = nullptr;
            const auto found = item(Uuid(target));
            const bool byUuid = found.has_value();
            if (found) {
                if (const auto* instance = qicad::getIf<board::FootprintInstanceItemPtr>(&*found)) {
                    footprint = &**instance;
                }
                if (!footprint) {
                    return unresolved();
                }
                // item() gives a copy: find the board's own.
                for (const board::Item& candidate : items()) {
                    if (const auto* instance = qicad::getIf<board::FootprintInstanceItemPtr>(&candidate); instance && (*instance)->uuid() == footprint->uuid()) {
                        footprint = &**instance;
                        break;
                    }
                }
            } else {
                for (const board::Item& candidate : items()) {
                    const auto* instance = qicad::getIf<board::FootprintInstanceItemPtr>(&candidate);
                    if (!instance) {
                        continue;
                    }
                    for (const auto& child : (*instance)->footprint.items) {
                        const auto* field = qicad::getIf<board::FootprintProperty>(&child);
                        if (field && field->name == "Reference" && equalIgnoringCase(field->attributes.text.text, target)) {
                            footprint = &**instance;
                        }
                    }
                    if (footprint) {
                        break;
                    }
                }
            }
            if (!footprint) {
                return unresolved();
            }
            // A field shown in its footprint may refer across again; past
            // the depth limit the reference is left as it is.
            // One that refers back to itself, directly or through others, is
            // left as it is.
            const auto key = std::pair(footprint, member);
            if (!resolvingCrossReferences.insert(key).second) {
                return std::nullopt;
            }
            ++crossReferenceDepth;
            const detail::FootprintValues values = detail::footprintValues(*footprint, *this, environment);
            --crossReferenceDepth;
            resolvingCrossReferences.erase(key);
            if (auto value = detail::footprintValue(values, member)) {
                return value;
            }
            if (byUuid) {
                if (auto reference = detail::footprintValue(values, "REFERENCE")) {
                    shownTarget = *reference;
                }
            }
            return unresolved();
        };
        const TextResolver builtIns = [&](const std::string& name) { return boardBuiltIn(*this, environment, name); };
        Sources sources{&titleBlockLookup, &crossReference, &builtIns};
        if (environment.project && environment.project->textVariables()) {
            sources.push_back(&*environment.project->textVariables());
        }
        sources.push_back(&propertyLookup);
        const DocumentCalculator calculator(environment);
        return expand(text, environment, sources, &calculator.context);
    }

    std::string Schematic::expandTextVariables(std::string_view text, const Environment& environment) const {
        const StringMap titleBlockValues = titleBlockVariables(titleBlock());
        // `${REFERENCE:FIELD}` across the hierarchy of the shown schematic,
        // else of this one; its pages are found only if one is asked for.
        const Schematic& root = environment.schematic ? *environment.schematic : *this;
        std::optional<std::vector<detail::SchematicPage>> pages;
        const TextResolver crossReference = [&](const std::string& name) -> std::optional<std::string> {
            if (name.find(':') == std::string::npos) {
                return std::nullopt;
            }
            if (!pages) {
                pages = detail::schematicPages(root, environment);
            }
            return detail::schematicCrossReference(*pages, environment, name);
        };
        const TextResolver builtIns = [&](const std::string& name) -> std::optional<std::string> {
            if (name == "FILENAME" && environment.schematicPath) {
                return environment.schematicPath->filename().string();
            }
            if (name == "VARIANT") {
                return environment.variant.value_or("");
            }
            return commonBuiltIn(environment, name);
        };
        Sources sources{&titleBlockValues, &crossReference, &builtIns};
        if (environment.project && environment.project->textVariables()) {
            sources.push_back(&*environment.project->textVariables());
        }
        const DocumentCalculator calculator(environment);
        return expand(text, environment, sources, &calculator.context);
    }

    Environment Environment::withTextScope(StringMap variables, TextResolver resolver) const {
        Environment out = *this;
        out.textVariables.insert(out.textVariables.begin(), std::move(variables));
        if (resolver) {
            out.textResolvers.insert(out.textResolvers.begin(), std::move(resolver));
        }
        return out;
    }

    std::string Environment::shownText(std::string_view text) const {
        if (text.find('{') == std::string_view::npos) {
            return std::string(text);
        }
        if (board) {
            return board->expandTextVariables(text, *this);
        }
        if (schematic) {
            return schematic->expandTextVariables(text, *this);
        }
        return std::string(text);
    }

}  // namespace qicad
