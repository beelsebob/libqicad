#include "KiCad/Board.hpp"
#include "KiCad/Board/BoardMetadata.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Schematic.hpp"

#include <cstddef>
#include <cstdlib>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace kicad {

    namespace {

        // A run of text-pass output; literal runs came from `\${...}` or
        // `\@{...}` and are not environment-expanded.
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

        // The index of the `}` matching the `{` just before `start`, counting
        // nested braces, or npos.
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

        // The text-variable sources, searched in order.
        using Sources = std::vector<const StringMap*>;

        std::optional<std::string> lookUpText(const Sources& sources, const std::string& name) {
            for (const StringMap* variables : sources) {
                if (auto found = variables->find(name); found != variables->end()) {
                    return found->second;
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

        void expandText(std::string_view text, const Sources& sources, int depth, std::vector<Piece>& out) {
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
                if (text[i] == '$' && i + 1 < text.size() && text[i + 1] == '{') {
                    const std::size_t end = matchingBrace(text, i + 2);
                    if (end != std::string_view::npos) {
                        std::vector<Piece> body;
                        expandText(text.substr(i + 2, end - i - 2), sources, depth, body);
                        const std::string name = flatten(body);
                        if (auto value = lookUpText(sources, name)) {
                            if (depth > 0) {
                                expandText(*value, sources, depth - 1, out);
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

        std::string expand(std::string_view text, const Environment& environment, const Sources& documentSources) {
            Sources sources;
            for (const StringMap& variables : environment.textVariables) {
                sources.push_back(&variables);
            }
            sources.insert(sources.end(), documentSources.begin(), documentSources.end());
            std::vector<Piece> pieces;
            expandText(text, sources, environment.textVariableDepth, pieces);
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

    }  // namespace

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
        Sources sources{&titleBlockValues};
        if (environment.project && environment.project->textVariables()) {
            sources.push_back(&*environment.project->textVariables());
        }
        sources.push_back(&legacyProperties);
        return expand(text, environment, sources);
    }

    std::string Schematic::expandTextVariables(std::string_view text, const Environment& environment) const {
        const StringMap titleBlockValues = titleBlockVariables(titleBlock());
        Sources sources{&titleBlockValues};
        if (environment.project && environment.project->textVariables()) {
            sources.push_back(&*environment.project->textVariables());
        }
        return expand(text, environment, sources);
    }

}  // namespace kicad
