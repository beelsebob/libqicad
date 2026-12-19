/// @file
/// Reading ISO 10303-21 exchange structures (STEP files) to copy them: the
/// clear-text encoding of ISO 10303-21 (its tokens, sections and instances),
/// and of the integrated resources only what placing a copied product needs:
/// the product structure of ISO 10303-44 (PRODUCT_DEFINITION,
/// NEXT_ASSEMBLY_USAGE_OCCURRENCE), shape definitions of ISO 10303-41
/// (PRODUCT_DEFINITION_SHAPE, SHAPE_DEFINITION_REPRESENTATION),
/// representations and their contexts of ISO 10303-43, and the units of
/// ISO 10303-41.
#include "Detail/StepSource.hpp"

#include <array>
#include <cctype>
#include <cstdlib>
#include <format>
#include <set>
#include <utility>

namespace qicad::detail::step {

    namespace {

        Error syntax(std::string what) { return Error{ErrorCode::InvalidSyntax, std::move(what)}; }

        bool keywordCharacter(char c) { return std::isupper(static_cast<unsigned char>(c)) || std::isdigit(static_cast<unsigned char>(c)) || c == '_'; }

        /// A recursive-descent reader of an instance's parameters, in text
        /// without spaces between tokens.
        class Parser {
        public:
            explicit Parser(std::string_view text) : _text(text) {}

            Result<std::vector<Record>> records() {
                std::vector<Record> out;
                if (peek() == '(') {
                    ++_at;
                    while (peek() != ')') {
                        auto one = record();
                        if (!one) {
                            return std::unexpected(one.error());
                        }
                        out.push_back(std::move(*one));
                    }
                    ++_at;
                } else {
                    auto one = record();
                    if (!one) {
                        return std::unexpected(one.error());
                    }
                    out.push_back(std::move(*one));
                }
                if (_at != _text.size()) {
                    return std::unexpected(syntax(std::format("unexpected text after the instance '{}'", _text.substr(_at, 20))));
                }
                return out;
            }

        private:
            char peek() const { return _at < _text.size() ? _text[_at] : '\0'; }

            /// A keyword, a user-defined one beginning with `!`.
            Result<std::string_view> keyword() {
                const std::size_t start = _at;
                if (peek() == '!') {
                    ++_at;
                }
                if (!std::isupper(static_cast<unsigned char>(peek()))) {
                    return std::unexpected(syntax(std::format("expected a keyword at '{}'", _text.substr(start, 20))));
                }
                while (_at < _text.size() && keywordCharacter(_text[_at])) {
                    ++_at;
                }
                return _text.substr(start, _at - start);
            }

            Result<Record> record() {
                auto name = keyword();
                if (!name) {
                    return std::unexpected(name.error());
                }
                auto parameters = list();
                if (!parameters) {
                    return std::unexpected(parameters.error());
                }
                return Record{*name, std::move(parameters->items)};
            }

            /// `(A,B,...)`.
            Result<Value> list() {
                const std::size_t start = _at;
                if (peek() != '(') {
                    return std::unexpected(syntax(std::format("expected '(' at '{}'", _text.substr(start, 20))));
                }
                ++_at;
                Value out;
                out.kind = Value::Kind::List;
                if (peek() != ')') {
                    while (true) {
                        auto item = value();
                        if (!item) {
                            return std::unexpected(item.error());
                        }
                        out.items.push_back(std::move(*item));
                        if (peek() == ',') {
                            ++_at;
                            continue;
                        }
                        break;
                    }
                }
                if (peek() != ')') {
                    return std::unexpected(syntax(std::format("expected ')' at '{}'", _text.substr(_at, 20))));
                }
                ++_at;
                out.text = _text.substr(start, _at - start);
                return out;
            }

            Result<Value> value() {
                const std::size_t start = _at;
                const char c = peek();
                Value out;
                if (c == '#') {
                    ++_at;
                    const std::size_t digits = _at;
                    while (_at < _text.size() && std::isdigit(static_cast<unsigned char>(_text[_at]))) {
                        ++_at;
                    }
                    if (_at == digits) {
                        return std::unexpected(syntax(std::format("expected an instance number at '{}'", _text.substr(start, 20))));
                    }
                    out.kind = Value::Kind::Reference;
                    out.reference = std::stoull(std::string(_text.substr(digits, _at - digits)));
                } else if (c == '(') {
                    return list();
                } else if (c == '\'') {
                    ++_at;
                    while (true) {
                        if (_at >= _text.size()) {
                            return std::unexpected(syntax("a string does not end"));
                        }
                        if (_text[_at] == '\'') {
                            if (_at + 1 < _text.size() && _text[_at + 1] == '\'') {
                                _at += 2;
                                continue;
                            }
                            ++_at;
                            break;
                        }
                        ++_at;
                    }
                } else if (c == '"') {
                    const std::size_t end = _text.find('"', _at + 1);
                    if (end == std::string_view::npos) {
                        return std::unexpected(syntax("a binary does not end"));
                    }
                    _at = end + 1;
                } else if (c == '.') {
                    const std::size_t end = _text.find('.', _at + 1);
                    if (end == std::string_view::npos) {
                        return std::unexpected(syntax("an enumeration does not end"));
                    }
                    _at = end + 1;
                } else if (c == '$' || c == '*') {
                    ++_at;
                } else if (std::isdigit(static_cast<unsigned char>(c)) || c == '+' || c == '-') {
                    ++_at;
                    while (_at < _text.size() && (std::isdigit(static_cast<unsigned char>(_text[_at])) || _text[_at] == '.' || _text[_at] == 'E' ||
                                                  _text[_at] == 'e' || _text[_at] == '+' || _text[_at] == '-')) {
                        ++_at;
                    }
                } else if (std::isupper(static_cast<unsigned char>(c)) || c == '!') {
                    auto name = keyword();
                    if (!name) {
                        return std::unexpected(name.error());
                    }
                    auto inner = list();
                    if (!inner) {
                        return std::unexpected(inner.error());
                    }
                    out.kind = Value::Kind::Typed;
                    out.name = *name;
                    out.items = std::move(inner->items);
                } else {
                    return std::unexpected(syntax(std::format("unexpected '{}' in an instance", _text.substr(start, 20))));
                }
                out.text = _text.substr(start, _at - start);
                return out;
            }

            std::string_view _text;
            std::size_t _at = 0;
        };

        const Record* recordNamed(const std::vector<Record>& records, std::string_view name) {
            for (const Record& record : records) {
                if (record.name == name) {
                    return &record;
                }
            }
            return nullptr;
        }

        std::optional<double> number(const Value& value) {
            const Value* v = &value;
            if (v->kind == Value::Kind::Typed && v->items.size() == 1) {
                v = &v->items.front();
            }
            if (v->kind != Value::Kind::Simple || v->text.empty()) {
                return std::nullopt;
            }
            const std::string text(v->text);
            char* end = nullptr;
            const double out = std::strtod(text.c_str(), &end);
            return end == text.c_str() + text.size() ? std::optional<double>(out) : std::nullopt;
        }

        /// The SI prefixes of ISO 10303-41.
        std::optional<double> prefixFactor(std::string_view prefix) {
            static constexpr std::array<std::pair<std::string_view, double>, 16> prefixes{{
                {".EXA.", 1e18},
                {".PETA.", 1e15},
                {".TERA.", 1e12},
                {".GIGA.", 1e9},
                {".MEGA.", 1e6},
                {".KILO.", 1e3},
                {".HECTO.", 1e2},
                {".DECA.", 1e1},
                {".DECI.", 1e-1},
                {".CENTI.", 1e-2},
                {".MILLI.", 1e-3},
                {".MICRO.", 1e-6},
                {".NANO.", 1e-9},
                {".PICO.", 1e-12},
                {".FEMTO.", 1e-15},
                {".ATTO.", 1e-18},
            }};
            if (prefix == "$") {
                return 1.0;
            }
            for (const auto& [name, factor] : prefixes) {
                if (name == prefix) {
                    return factor;
                }
            }
            return std::nullopt;
        }

    }  // namespace

    Result<std::vector<Record>> records(std::string_view text) { return Parser(text).records(); }

    std::string_view typeOf(std::string_view text) {
        if (text.empty() || text.front() == '(') {
            return {};
        }
        return text.substr(0, text.find('('));
    }

    std::size_t Source::referenceAt(const Entity& entity, std::uint32_t at) {
        std::size_t id = 0;
        for (std::size_t i = at + 1; i < entity.text.size() && std::isdigit(static_cast<unsigned char>(entity.text[i])); ++i) {
            id = id * 10 + static_cast<std::size_t>(entity.text[i] - '0');
        }
        return id;
    }

    std::optional<std::size_t> Source::indexOf(std::size_t id) const {
        const auto found = _index.find(id);
        return found == _index.end() ? std::nullopt : std::optional<std::size_t>(found->second);
    }

    Result<Source> Source::parse(std::string_view text) {
        Source out;
        enum class Section { None, Header, Data, Other };
        Section section = Section::None;
        bool started = false;
        bool data = false;
        std::size_t i = 0;
        std::string statement;
        std::vector<std::uint32_t> references;
        while (true) {
            // One statement, to its semicolon, without comments or spaces.
            statement.clear();
            references.clear();
            int depth = 0;
            bool complete = false;
            while (i < text.size()) {
                const char c = text[i];
                if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
                    const std::size_t end = text.find("*/", i + 2);
                    if (end == std::string_view::npos) {
                        return std::unexpected(syntax("a comment does not end"));
                    }
                    i = end + 2;
                    continue;
                }
                if (c == '\'') {
                    std::size_t j = i + 1;
                    while (true) {
                        if (j >= text.size()) {
                            return std::unexpected(syntax("a string does not end"));
                        }
                        if (text[j] == '\'') {
                            if (j + 1 < text.size() && text[j + 1] == '\'') {
                                j += 2;
                                continue;
                            }
                            break;
                        }
                        ++j;
                    }
                    statement.append(text.substr(i, j + 1 - i));
                    i = j + 1;
                    continue;
                }
                if (c == '"') {
                    const std::size_t end = text.find('"', i + 1);
                    if (end == std::string_view::npos) {
                        return std::unexpected(syntax("a binary does not end"));
                    }
                    statement.append(text.substr(i, end + 1 - i));
                    i = end + 1;
                    continue;
                }
                ++i;
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                    continue;
                }
                if (c == ';' && depth == 0) {
                    complete = true;
                    break;
                }
                if (c == '(') {
                    ++depth;
                } else if (c == ')' && --depth < 0) {
                    return std::unexpected(syntax("a parenthesis closes that was not opened"));
                } else if (c == '#' && i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
                    references.push_back(static_cast<std::uint32_t>(statement.size()));
                }
                statement += c;
            }
            if (!complete) {
                if (!started) {
                    return std::unexpected(syntax("not an ISO 10303-21 file"));
                }
                if (!statement.empty()) {
                    return std::unexpected(syntax("the file ends inside a statement"));
                }
                break;
            }
            if (!started) {
                if (statement != "ISO-10303-21") {
                    return std::unexpected(syntax("not an ISO 10303-21 file"));
                }
                started = true;
                continue;
            }
            if (statement == "END-ISO-10303-21") {
                break;
            }
            if (statement == "ENDSEC") {
                section = Section::None;
                continue;
            }
            if (section == Section::None) {
                if (statement == "HEADER") {
                    section = Section::Header;
                } else if (statement == "DATA" || statement.starts_with("DATA(")) {
                    section = Section::Data;
                    data = true;
                } else {
                    section = Section::Other;
                }
                continue;
            }
            if (section != Section::Data) {
                continue;
            }
            // `#N=...`.
            if (references.empty() || references.front() != 0) {
                return std::unexpected(syntax(std::format("not an entity instance: '{}'", statement.substr(0, 40))));
            }
            const std::size_t equals = statement.find('=');
            Entity entity;
            entity.text = statement;
            entity.id = referenceAt(entity, 0);
            if (equals == std::string::npos || equals != statement.find_first_not_of("0123456789", 1)) {
                return std::unexpected(syntax(std::format("not an entity instance: '{}'", statement.substr(0, 40))));
            }
            entity.text = statement.substr(equals + 1);
            for (std::size_t k = 1; k < references.size(); ++k) {
                entity.references.push_back(references[k] - static_cast<std::uint32_t>(equals + 1));
            }
            if (!out._index.emplace(entity.id, out._entities.size()).second) {
                return std::unexpected(syntax(std::format("#{} is defined twice", entity.id)));
            }
            out._entities.push_back(std::move(entity));
        }
        if (!started) {
            return std::unexpected(syntax("not an ISO 10303-21 file"));
        }
        if (!data) {
            return std::unexpected(syntax("the file has no data section"));
        }
        for (const Entity& entity : out._entities) {
            for (const std::uint32_t at : entity.references) {
                const std::size_t id = referenceAt(entity, at);
                const auto found = out._index.find(id);
                if (found == out._index.end()) {
                    return std::unexpected(syntax(std::format("#{} refers to #{}, which the file does not define", entity.id, id)));
                }
                out._entities[found->second].referenced = true;
            }
        }
        if (auto analysed = out.analyse(); !analysed) {
            return std::unexpected(analysed.error());
        }
        return out;
    }

    std::optional<double> Source::millimetres(std::size_t unit, int depth) const {
        const auto index = indexOf(unit);
        if (!index || depth > 8) {
            return std::nullopt;
        }
        auto parts = records(_entities[*index].text);
        if (!parts) {
            return std::nullopt;
        }
        if (const Record* si = recordNamed(*parts, "SI_UNIT"); si && si->parameters.size() == 2) {
            const auto factor = prefixFactor(si->parameters[0].text);
            if (!factor || si->parameters[1].text != ".METRE.") {
                return std::nullopt;
            }
            return *factor * 1000.0;
        }
        if (const Record* converted = recordNamed(*parts, "CONVERSION_BASED_UNIT");
            converted && converted->parameters.size() == 2 && converted->parameters[1].kind == Value::Kind::Reference) {
            const auto measureIndex = indexOf(converted->parameters[1].reference);
            if (!measureIndex) {
                return std::nullopt;
            }
            auto measure = records(_entities[*measureIndex].text);
            if (!measure || measure->size() != 1 || measure->front().parameters.size() != 2 ||
                measure->front().parameters[1].kind != Value::Kind::Reference) {
                return std::nullopt;
            }
            const auto value = number(measure->front().parameters[0]);
            const auto base = millimetres(measure->front().parameters[1].reference, depth + 1);
            if (!value || !base) {
                return std::nullopt;
            }
            return *value * *base;
        }
        return std::nullopt;
    }

    Result<void> Source::analyse() {
        std::vector<std::size_t> definitions;
        std::set<std::size_t> used;
        std::unordered_map<std::size_t, std::size_t> shapes;  // PRODUCT_DEFINITION_SHAPE -> its definition
        std::vector<std::pair<std::size_t, std::size_t>> represented;  // SHAPE_DEFINITION_REPRESENTATION: shape, representation
        const auto reference = [](const Record& record, std::size_t at) -> std::optional<std::size_t> {
            if (at < record.parameters.size() && record.parameters[at].kind == Value::Kind::Reference) {
                return record.parameters[at].reference;
            }
            return std::nullopt;
        };
        for (const Entity& entity : _entities) {
            const std::string_view type = typeOf(entity.text);
            if (type.empty()) {
                auto parts = records(entity.text);
                if (!parts) {
                    return std::unexpected(parts.error());
                }
                if (recordNamed(*parts, "PRODUCT_DEFINITION")) {
                    definitions.push_back(entity.id);
                }
                if (const Record* units = recordNamed(*parts, "GLOBAL_UNIT_ASSIGNED_CONTEXT");
                    units && units->parameters.size() == 1 && units->parameters[0].kind == Value::Kind::List) {
                    for (const Value& unit : units->parameters[0].items) {
                        if (unit.kind != Value::Kind::Reference) {
                            continue;
                        }
                        const auto index = indexOf(unit.reference);
                        if (index && typeOf(_entities[*index].text).empty()) {
                            auto unitParts = records(_entities[*index].text);
                            if (unitParts && recordNamed(*unitParts, "LENGTH_UNIT")) {
                                _contexts.push_back(Context{entity.id, unit.reference, millimetres(unit.reference, 0)});
                                break;
                            }
                        }
                    }
                }
                continue;
            }
            if (type == "PRODUCT_DEFINITION" || type == "PRODUCT_DEFINITION_WITH_ASSOCIATED_DOCUMENTS") {
                definitions.push_back(entity.id);
            } else if (type == "NEXT_ASSEMBLY_USAGE_OCCURRENCE" || type == "PRODUCT_DEFINITION_SHAPE" || type == "SHAPE_DEFINITION_REPRESENTATION") {
                auto parts = records(entity.text);
                if (!parts) {
                    return std::unexpected(parts.error());
                }
                const Record& record = parts->front();
                if (type == "NEXT_ASSEMBLY_USAGE_OCCURRENCE") {
                    if (const auto related = reference(record, 4)) {
                        used.insert(*related);
                    }
                } else if (type == "PRODUCT_DEFINITION_SHAPE") {
                    if (const auto definition = reference(record, 2)) {
                        shapes.emplace(entity.id, *definition);
                    }
                } else {
                    const auto shape = reference(record, 0);
                    const auto representation = reference(record, 1);
                    if (shape && representation) {
                        represented.emplace_back(*shape, *representation);
                    }
                }
            }
        }

        for (const std::size_t definition : definitions) {
            if (used.contains(definition)) {
                continue;
            }
            for (const auto& [shape, representation] : represented) {
                const auto found = shapes.find(shape);
                if (found == shapes.end() || found->second != definition) {
                    continue;
                }
                const auto index = indexOf(representation);
                if (!index) {
                    continue;
                }
                const std::string& repText = _entities[*index].text;
                auto parts = records(repText);
                if (!parts) {
                    return std::unexpected(parts.error());
                }
                for (const Record& record : *parts) {
                    if (record.parameters.size() >= 3 && record.parameters[1].kind == Value::Kind::List &&
                        record.parameters[2].kind == Value::Kind::Reference) {
                        const Value& items = record.parameters[1];
                        Root root;
                        root.definition = definition;
                        root.representation = representation;
                        root.itemsEnd = static_cast<std::size_t>(items.text.data() - repText.data()) + items.text.size() - 1;
                        root.itemsEmpty = items.items.empty();
                        _roots.push_back(root);
                        break;
                    }
                }
                if (!_roots.empty() && _roots.back().definition == definition) {
                    break;
                }
            }
        }
        if (_roots.empty()) {
            return std::unexpected(Error{ErrorCode::InvalidValue, "the file has no product with a shape"});
        }
        return {};
    }

}  // namespace qicad::detail::step
