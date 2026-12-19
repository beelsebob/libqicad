/// @file
/// Assembly profiles and the BoM and placement files they lay out
/// (docs/Assembly Profile Format.md).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "Detail/Copper.hpp"
#include "Detail/Files.hpp"
#include "Detail/FootprintVariables.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Assembly.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"

namespace qicad {

    namespace {

        using board::AssemblyColumn;
        using board::AssemblyFile;
        using board::AssemblyInclude;
        using board::AssemblyProfile;
        using board::BomProfile;
        using board::PlacementProfile;
        using JsonValue = nlohmann::json;

        std::unexpected<Error> fail(ErrorCode code, std::string message) {
            return std::unexpected(Error{code, std::move(message)});
        }

        // --- reading profiles ----------------------------------------------------

        /// A JSON object of a profile, read member by member, at `path`.
        class Members {
        public:
            Members(const JsonValue& object, std::string path)
            : _object(object)
            , _path(std::move(path))
            {}

            /// `value` as an object at `path`, if it is one.
            static Result<Members> of(const JsonValue& value, const std::string& path) {
                if (!value.is_object()) {
                    return fail(ErrorCode::TypeMismatch, path + " must be an object");
                }
                return Members(value, path);
            }

            /// Fails on a member not among `known` (those starting `_` aside).
            [[nodiscard]] Result<void> only(std::initializer_list<std::string_view> known) const {
                for (const auto& [key, value] : _object.items()) {
                    if (!key.starts_with('_') && std::ranges::find(known, std::string_view(key)) == known.end()) {
                        return fail(ErrorCode::InvalidValue, at(key) + " is not a member this format has");
                    }
                }
                return {};
            }

            [[nodiscard]] std::string at(std::string_view key) const { return _path + "." + std::string(key); }

            [[nodiscard]] const JsonValue* find(std::string_view key) const {
                const auto found = _object.find(std::string(key));
                return found == _object.end() ? nullptr : &*found;
            }

            [[nodiscard]] Result<std::optional<std::string>> string(std::string_view key) const {
                const JsonValue* value = find(key);
                if (!value) {
                    return std::nullopt;
                }
                if (!value->is_string()) {
                    return fail(ErrorCode::TypeMismatch, at(key) + " must be a string");
                }
                return value->get<std::string>();
            }

            [[nodiscard]] Result<std::string> requiredString(std::string_view key) const {
                auto value = string(key);
                if (!value) {
                    return std::unexpected(value.error());
                }
                if (!*value) {
                    return fail(ErrorCode::MissingRequiredField, at(key) + " is required");
                }
                return std::move(**value);
            }

            [[nodiscard]] Result<std::optional<bool>> boolean(std::string_view key) const {
                const JsonValue* value = find(key);
                if (!value) {
                    return std::nullopt;
                }
                if (!value->is_boolean()) {
                    return fail(ErrorCode::TypeMismatch, at(key) + " must be true or false");
                }
                return value->get<bool>();
            }

            [[nodiscard]] Result<std::optional<double>> number(std::string_view key) const {
                const JsonValue* value = find(key);
                if (!value) {
                    return std::nullopt;
                }
                if (!value->is_number()) {
                    return fail(ErrorCode::TypeMismatch, at(key) + " must be a number");
                }
                const double number = value->get<double>();
                if (!std::isfinite(number)) {
                    return fail(ErrorCode::OutOfRange, at(key) + " must be finite");
                }
                return number;
            }

            /// An integer member from `low` to `high`.
            [[nodiscard]] Result<std::optional<long long>> integer(std::string_view key, long long low, long long high) const {
                const JsonValue* value = find(key);
                if (!value) {
                    return std::nullopt;
                }
                if (!value->is_number_integer()) {
                    return fail(ErrorCode::TypeMismatch, at(key) + " must be a whole number");
                }
                const long long number = value->get<long long>();
                if (number < low || number > high) {
                    return fail(ErrorCode::OutOfRange, at(key) + " must be from " + std::to_string(low) + " to " + std::to_string(high));
                }
                return number;
            }

            /// A string, or with `list` an array of them, as an array.
            [[nodiscard]] Result<std::optional<std::vector<std::string>>> strings(std::string_view key, bool single) const {
                const JsonValue* value = find(key);
                if (!value) {
                    return std::nullopt;
                }
                if (single && value->is_string()) {
                    return std::vector<std::string>{value->get<std::string>()};
                }
                if (!value->is_array()) {
                    return fail(ErrorCode::TypeMismatch, at(key) + (single ? " must be a string or an array of strings" : " must be an array of strings"));
                }
                std::vector<std::string> out;
                for (const JsonValue& element : *value) {
                    if (!element.is_string()) {
                        return fail(ErrorCode::TypeMismatch, at(key) + " must hold only strings");
                    }
                    out.push_back(element.get<std::string>());
                }
                return out;
            }

            /// A member that must be one of `choices`, given as their names.
            template <class E>
            [[nodiscard]] Result<void> choice(std::string_view key, E& out, std::initializer_list<std::pair<std::string_view, E>> choices) const {
                auto value = string(key);
                if (!value) {
                    return std::unexpected(value.error());
                }
                if (!*value) {
                    return {};
                }
                for (const auto& [name, chosen] : choices) {
                    if (**value == name) {
                        out = chosen;
                        return {};
                    }
                }
                std::string names;
                for (const auto& [name, chosen] : choices) {
                    names += (names.empty() ? "" : ", ") + std::string(name);
                }
                return fail(ErrorCode::InvalidValue, at(key) + " must be one of " + names);
            }

        private:
            const JsonValue& _object;
            std::string _path;
        };

/// Bails out of the enclosing function with `result`'s error, if it has one.
#define QICAD_TRY(result)                              \
    do {                                               \
        if (auto&& _tried = (result); !_tried) {       \
            return std::unexpected(_tried.error());    \
        }                                              \
    } while (false)

        Result<AssemblyFile> readFile(const JsonValue& value, const std::string& path, bool placement) {
            auto members = Members::of(value, path);
            QICAD_TRY(members);
            QICAD_TRY(members->only({"name", "delimiter", "header"}));
            AssemblyFile file;
            const JsonValue* name = members->find("name");
            if (!name) {
                return fail(ErrorCode::MissingRequiredField, members->at("name") + " is required");
            }
            if (name->is_string()) {
                file.name = name->get<std::string>();
            } else if (placement && name->is_object()) {
                Members sides(*name, members->at("name"));
                QICAD_TRY(sides.only({"top", "bottom"}));
                auto top = sides.requiredString("top");
                QICAD_TRY(top);
                auto bottom = sides.requiredString("bottom");
                QICAD_TRY(bottom);
                file.name = std::move(*top);
                file.bottomName = std::move(*bottom);
            } else {
                return fail(ErrorCode::TypeMismatch, members->at("name") + (placement ? " must be a string or an object of top and bottom" : " must be a string"));
            }
            if (file.name.empty() || (file.bottomName && file.bottomName->empty())) {
                return fail(ErrorCode::InvalidValue, members->at("name") + " must not be empty");
            }
            auto delimiter = members->string("delimiter");
            QICAD_TRY(delimiter);
            if (*delimiter) {
                if ((*delimiter)->size() != 1 || (**delimiter)[0] == '"' || (**delimiter)[0] == '\r' || (**delimiter)[0] == '\n') {
                    return fail(ErrorCode::InvalidValue, members->at("delimiter") + " must be one character, not a quote or line end");
                }
                file.delimiter = (**delimiter)[0];
            }
            auto header = members->boolean("header");
            QICAD_TRY(header);
            file.header = header->value_or(true);
            return file;
        }

        Result<AssemblyInclude> readInclude(const JsonValue* value, const std::string& path, AssemblyInclude include) {
            if (!value) {
                return include;
            }
            auto members = Members::of(*value, path);
            QICAD_TRY(members);
            QICAD_TRY(members->only({"smd", "tht", "other", "dnp"}));
            for (const auto& [key, member] : {std::pair{"smd", &AssemblyInclude::smd}, std::pair{"tht", &AssemblyInclude::tht},
                                              std::pair{"other", &AssemblyInclude::other}, std::pair{"dnp", &AssemblyInclude::dnp}}) {
                auto flag = members->boolean(key);
                QICAD_TRY(flag);
                if (*flag) {
                    include.*member = **flag;
                }
            }
            return include;
        }

        Result<std::vector<AssemblyColumn>> readColumns(const JsonValue* value, const std::string& path, std::initializer_list<std::string_view> fields) {
            if (!value) {
                return fail(ErrorCode::MissingRequiredField, path + " is required");
            }
            if (!value->is_array() || value->empty()) {
                return fail(ErrorCode::TypeMismatch, path + " must be an array of at least one column");
            }
            std::vector<AssemblyColumn> columns;
            for (std::size_t i = 0; i < value->size(); ++i) {
                auto members = Members::of((*value)[i], path + "[" + std::to_string(i) + "]");
                QICAD_TRY(members);
                QICAD_TRY(members->only({"header", "field", "text", "default", "literal", "map"}));
                AssemblyColumn column;
                auto header = members->requiredString("header");
                QICAD_TRY(header);
                column.header = std::move(*header);
                auto field = members->string("field");
                QICAD_TRY(field);
                auto text = members->strings("text", true);
                QICAD_TRY(text);
                auto literal = members->string("literal");
                QICAD_TRY(literal);
                if (int(field->has_value()) + int(text->has_value()) + int(literal->has_value()) != 1) {
                    return fail(ErrorCode::InvalidValue, path + "[" + std::to_string(i) + "] must have exactly one of field, text and literal");
                }
                if (*field) {
                    if (std::ranges::find(fields, std::string_view(**field)) == fields.end()) {
                        std::string names;
                        for (const std::string_view name : fields) {
                            names += (names.empty() ? "" : ", ") + std::string(name);
                        }
                        return fail(ErrorCode::InvalidValue, members->at("field") + " must be one of " + names);
                    }
                    column.field = std::move(**field);
                }
                if (*text) {
                    if ((*text)->empty()) {
                        return fail(ErrorCode::InvalidValue, members->at("text") + " must give at least one candidate");
                    }
                    column.text = std::move(**text);
                }
                column.literal = std::move(*literal);
                auto fallback = members->string("default");
                QICAD_TRY(fallback);
                if (*fallback && column.text.empty()) {
                    return fail(ErrorCode::InvalidValue, members->at("default") + " is only for a text column");
                }
                column.fallback = fallback->value_or("");
                if (const JsonValue* map = members->find("map")) {
                    if (!map->is_object()) {
                        return fail(ErrorCode::TypeMismatch, members->at("map") + " must be an object of strings");
                    }
                    for (const auto& [from, to] : map->items()) {
                        if (!to.is_string()) {
                            return fail(ErrorCode::TypeMismatch, members->at("map") + "." + from + " must be a string");
                        }
                        column.map.emplace(from, to.get<std::string>());
                    }
                }
                columns.push_back(std::move(column));
            }
            return columns;
        }

        Result<PlacementProfile> readPlacement(const JsonValue& value) {
            const std::string path = "placement";
            auto members = Members::of(value, path);
            QICAD_TRY(members);
            QICAD_TRY(members->only({"file", "units", "origin", "include", "side", "rotation", "columns"}));
            PlacementProfile out;
            const JsonValue* file = members->find("file");
            if (!file) {
                return fail(ErrorCode::MissingRequiredField, members->at("file") + " is required");
            }
            auto read = readFile(*file, members->at("file"), true);
            QICAD_TRY(read);
            out.file = std::move(*read);
            if (const JsonValue* units = members->find("units")) {
                auto u = Members::of(*units, members->at("units"));
                QICAD_TRY(u);
                QICAD_TRY(u->only({"unit", "decimals", "suffix"}));
                using Unit = PlacementProfile::Unit;
                QICAD_TRY(u->choice("unit", out.unit, {{"mm", Unit::Millimetres}, {"mil", Unit::Mils}, {"in", Unit::Inches}}));
                auto decimals = u->integer("decimals", 0, 9);
                QICAD_TRY(decimals);
                out.decimals = static_cast<int>(decimals->value_or(out.decimals));
                auto suffix = u->boolean("suffix");
                QICAD_TRY(suffix);
                out.unitSuffix = suffix->value_or(false);
            }
            using Origin = PlacementProfile::Origin;
            QICAD_TRY(members->choice("origin", out.origin,
                                      {{"absolute", Origin::Absolute}, {"drill", Origin::Drill}, {"grid", Origin::Grid}, {"boardLowerLeft", Origin::BoardLowerLeft}}));
            auto include = readInclude(members->find("include"), members->at("include"), AssemblyInclude{});
            QICAD_TRY(include);
            out.include = *include;
            if (const JsonValue* side = members->find("side")) {
                auto s = Members::of(*side, members->at("side"));
                QICAD_TRY(s);
                QICAD_TRY(s->only({"top", "bottom"}));
                auto top = s->string("top");
                QICAD_TRY(top);
                auto bottom = s->string("bottom");
                QICAD_TRY(bottom);
                out.top = top->value_or(out.top);
                out.bottom = bottom->value_or(out.bottom);
            }
            if (const JsonValue* rotation = members->find("rotation")) {
                auto r = Members::of(*rotation, members->at("rotation"));
                QICAD_TRY(r);
                QICAD_TRY(r->only({"min", "decimals", "bottom", "offsetFields"}));
                auto min = r->number("min");
                QICAD_TRY(min);
                out.rotationMin = min->value_or(0.0);
                auto decimals = r->integer("decimals", 0, 9);
                QICAD_TRY(decimals);
                out.rotationDecimals = static_cast<int>(decimals->value_or(out.rotationDecimals));
                using Bottom = PlacementProfile::BottomRotation;
                QICAD_TRY(r->choice("bottom", out.bottomRotation, {{"asTop", Bottom::AsTop}, {"negated", Bottom::Negated}}));
                auto fields = r->strings("offsetFields", false);
                QICAD_TRY(fields);
                out.offsetFields = fields->value_or(std::vector<std::string>{});
            }
            auto columns = readColumns(members->find("columns"), members->at("columns"), {"designator", "x", "y", "rotation", "side", "mountType"});
            QICAD_TRY(columns);
            out.columns = std::move(*columns);
            return out;
        }

        Result<BomProfile> readBom(const JsonValue& value) {
            const std::string path = "bom";
            auto members = Members::of(value, path);
            QICAD_TRY(members);
            QICAD_TRY(members->only({"file", "include", "designators", "columns"}));
            BomProfile out;
            const JsonValue* file = members->find("file");
            if (!file) {
                return fail(ErrorCode::MissingRequiredField, members->at("file") + " is required");
            }
            auto read = readFile(*file, members->at("file"), false);
            QICAD_TRY(read);
            out.file = std::move(*read);
            auto include = readInclude(members->find("include"), members->at("include"), AssemblyInclude{.smd = true, .tht = true});
            QICAD_TRY(include);
            out.include = *include;
            if (const JsonValue* designators = members->find("designators")) {
                auto d = Members::of(*designators, members->at("designators"));
                QICAD_TRY(d);
                QICAD_TRY(d->only({"separator", "maxPerRow"}));
                auto separator = d->string("separator");
                QICAD_TRY(separator);
                out.separator = separator->value_or(out.separator);
                auto most = d->integer("maxPerRow", 1, 1'000'000'000);
                QICAD_TRY(most);
                if (*most) {
                    out.maxPerRow = static_cast<std::size_t>(**most);
                }
            }
            auto columns = readColumns(members->find("columns"), members->at("columns"), {"designators", "quantity", "lineNumber", "mountType"});
            QICAD_TRY(columns);
            out.columns = std::move(*columns);
            return out;
        }

        // --- writing -------------------------------------------------------------

        /// `a` before `b` in natural order: prefix as text, then its number by
        /// value (none first), then the rest as text.
        bool naturalLess(const std::string& a, const std::string& b) {
            const auto split = [](const std::string& s) {
                std::size_t digits = 0;
                while (digits < s.size() && !std::isdigit(static_cast<unsigned char>(s[digits]))) {
                    ++digits;
                }
                std::size_t end = digits;
                while (end < s.size() && std::isdigit(static_cast<unsigned char>(s[end]))) {
                    ++end;
                }
                std::string number = s.substr(digits, end - digits);
                const std::size_t nonzero = number.find_first_not_of('0');
                number = nonzero == std::string::npos ? (number.empty() ? "" : "0") : number.substr(nonzero);
                return std::tuple{s.substr(0, digits), end > digits, number.size(), number, s.substr(end)};
            };
            return split(a) < split(b);
        }

        /// `value` to `decimals` places, without a sign on zero.
        std::string fixed(double value, int decimals) {
            char buffer[64];
            std::snprintf(buffer, sizeof buffer, "%.*f", decimals, value);
            std::string out = buffer;
            if (out.starts_with('-') && out.find_first_not_of("-0.") == std::string::npos) {
                out.erase(0, 1);
            }
            return out;
        }

        /// `value` to at most `decimals` places, trailing zeroes dropped.
        std::string trimmed(double value, int decimals) {
            std::string out = fixed(value, decimals);
            if (out.find('.') != std::string::npos) {
                out.erase(out.find_last_not_of('0') + 1);
                if (out.ends_with('.')) {
                    out.pop_back();
                }
            }
            return out == "-0" ? "0" : out;
        }

        /// `fields` as one line, quoted as RFC 4180 has it.
        std::string csvLine(const std::vector<std::string>& fields, char delimiter) {
            std::string line;
            for (std::size_t i = 0; i < fields.size(); ++i) {
                if (i) {
                    line += delimiter;
                }
                const std::string& field = fields[i];
                if (field.find_first_of(std::string{delimiter, '"', '\r', '\n'}) == std::string::npos) {
                    line += field;
                    continue;
                }
                line += '"';
                for (const char c : field) {
                    line += c;
                    if (c == '"') {
                        line += '"';
                    }
                }
                line += '"';
            }
            return line + "\r\n";
        }

        std::string replaceBaseName(std::string name, const std::string& baseName) {
            static constexpr std::string_view token = "${BASENAME}";
            for (std::size_t at = name.find(token); at != std::string::npos; at = name.find(token, at + baseName.size())) {
                name.replace(at, token.size(), baseName);
            }
            return name;
        }

        /// One footprint as an assembly file sees it.
        struct Part {
            const board::FootprintInstanceItem* footprint = nullptr;
            detail::FootprintValues values;
            Environment scope;
            std::string reference;
            std::string mountType;
            bool dnp = false;
            bool bottom = false;
            bool excludedFromBom = false;
            bool excludedFromPositionFiles = false;

            [[nodiscard]] std::string variable(const std::string& name) const {
                const auto found = values.variables.find(name);
                return found == values.variables.end() ? std::string{} : found->second;
            }
        };

        /// The board's footprints with a reference, under `environment`.
        std::vector<Part> partsOf(const Board& board, const Environment& environment) {
            std::vector<Part> parts;
            for (const board::Item& item : board.items()) {
                const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                if (!footprint) {
                    continue;
                }
                Part part{.footprint = footprint, .values = detail::footprintValues(*footprint, board, environment), .scope = environment};
                if (auto scope = detail::footprintScope(*footprint, environment)) {
                    part.scope = std::move(*scope);
                }
                part.reference = part.variable("REFERENCE");
                if (part.reference.empty()) {
                    continue;
                }
                const auto& attributes = footprint->footprint.attributes;
                const auto has = [&](std::string_view name) { return std::ranges::find(attributes, name) != attributes.end(); };
                part.mountType = has("through_hole") ? "tht" : has("smd") ? "smd" : "other";
                part.dnp = !part.variable("DNP").empty();
                part.bottom = footprint->layer() == "B.Cu";
                part.excludedFromBom = !part.variable("EXCLUDE_FROM_BOM").empty();
                part.excludedFromPositionFiles = !part.variable("EXCLUDE_FROM_POS_FILES").empty();
                parts.push_back(std::move(part));
            }
            std::ranges::stable_sort(parts, naturalLess, &Part::reference);
            return parts;
        }

        bool included(const Part& part, const AssemblyInclude& include) {
            if (part.dnp && !include.dnp) {
                return false;
            }
            return part.mountType == "smd" ? include.smd : part.mountType == "tht" ? include.tht : include.other;
        }

        /// What a text or literal column gives `part`; a field's is the caller's.
        std::string shown(const AssemblyColumn& column, const Part& part) {
            if (column.literal) {
                return *column.literal;
            }
            for (const std::string& candidate : column.text) {
                std::string text = detail::shownText(candidate, part.scope, {});
                if (!text.empty() && text.find("${") == std::string::npos) {
                    return text;
                }
            }
            return column.fallback;
        }

        std::string mapped(const AssemblyColumn& column, std::string value) {
            const auto found = column.map.find(value);
            return found == column.map.end() ? value : found->second;
        }

        Environment withBoard(const Board& board, const Environment& environment) {
            Environment out = environment;
            if (!out.board) {
                out.board = &board;
            }
            return out;
        }

        /// The point placement coordinates are measured from.
        Point2d placementOrigin(const Board& board, PlacementProfile::Origin origin) {
            using Origin = PlacementProfile::Origin;
            const auto& setup = board.setup();
            switch (origin) {
            case Origin::Absolute:
                return {};
            case Origin::Drill:
                return setup ? setup->auxiliaryAxisOrigin.value_or(Point2d{}) : Point2d{};
            case Origin::Grid:
                return setup ? setup->gridOrigin.value_or(Point2d{}) : Point2d{};
            case Origin::BoardLowerLeft: {
                std::optional<Point2d> lowerLeft;
                for (const detail::EdgeCut& cut : detail::edgeCuts(board)) {
                    const auto box = cut.edges.boundingBox();
                    const Point2d corner(box.min().x(), box.max().y());
                    lowerLeft = lowerLeft ? Point2d(std::min(lowerLeft->x(), corner.x()), std::max(lowerLeft->y(), corner.y())) : corner;
                }
                return lowerLeft.value_or(Point2d{});
            }
            }
            return {};
        }

    }  // namespace

    // --- profiles ------------------------------------------------------------------

    Result<board::AssemblyProfile> board::AssemblyProfile::parse(std::string_view text) {
        const JsonValue root = JsonValue::parse(text, nullptr, false);
        if (root.is_discarded()) {
            return fail(ErrorCode::InvalidJson, "the assembly profile is not JSON");
        }
        auto members = Members::of(root, "profile");
        QICAD_TRY(members);
        QICAD_TRY(members->only({"formatVersion", "vendor", "notes", "sources", "placement", "bom"}));
        const JsonValue* version = members->find("formatVersion");
        if (!version) {
            return fail(ErrorCode::MissingRequiredField, "profile.formatVersion is required");
        }
        if (!version->is_number_integer()) {
            return fail(ErrorCode::TypeMismatch, "profile.formatVersion must be a whole number");
        }
        if (version->get<long long>() > 1) {
            return fail(ErrorCode::UnsupportedVersion, "assembly profile format version " + std::to_string(version->get<long long>()) + " is newer than 1");
        }
        if (version->get<long long>() < 1) {
            return fail(ErrorCode::InvalidValue, "profile.formatVersion must be 1");
        }
        AssemblyProfile out;
        auto vendor = members->requiredString("vendor");
        QICAD_TRY(vendor);
        out.vendor = std::move(*vendor);
        auto notes = members->strings("notes", false);
        QICAD_TRY(notes);
        out.notes = notes->value_or(std::vector<std::string>{});
        auto sources = members->strings("sources", false);
        QICAD_TRY(sources);
        out.sources = sources->value_or(std::vector<std::string>{});
        if (const JsonValue* placement = members->find("placement")) {
            auto read = readPlacement(*placement);
            QICAD_TRY(read);
            out.placement = std::move(*read);
        }
        if (const JsonValue* bom = members->find("bom")) {
            auto read = readBom(*bom);
            QICAD_TRY(read);
            out.bom = std::move(*read);
        }
        return out;
    }

    Result<board::AssemblyProfile> board::AssemblyProfile::read(const std::filesystem::path& path) {
        auto text = detail::readFile(path);
        QICAD_TRY(text);
        auto profile = parse(*text);
        if (!profile) {
            return fail(profile.error().code, path.string() + ": " + profile.error().message);
        }
        return profile;
    }

    std::vector<std::filesystem::path> board::AssemblyProfile::directories() {
        std::vector<std::filesystem::path> out;
        if (const char* list = std::getenv("QICAD_ASSEMBLY_PROFILES")) {
#ifdef _WIN32
            constexpr char separator = ';';
#else
            constexpr char separator = ':';
#endif
            const std::string_view text = list;
            for (std::size_t start = 0; start <= text.size();) {
                std::size_t end = text.find(separator, start);
                if (end == std::string_view::npos) {
                    end = text.size();
                }
                if (end > start) {
                    out.emplace_back(std::string(text.substr(start, end - start)));
                }
                start = end + 1;
            }
        }
#ifdef QICAD_ASSEMBLY_PROFILES_DIR
        out.emplace_back(QICAD_ASSEMBLY_PROFILES_DIR);
#endif
        return out;
    }

    std::vector<std::string> board::AssemblyProfile::names() {
        std::set<std::string> names;
        for (const auto& directory : directories()) {
            std::error_code error;
            for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
                if (entry.path().extension() == ".json") {
                    names.insert(entry.path().stem().string());
                }
            }
        }
        return {names.begin(), names.end()};
    }

    Result<board::AssemblyProfile> board::AssemblyProfile::named(std::string_view name) {
        if (name.empty() || name.find_first_of("/\\") != std::string_view::npos || name.starts_with('.')) {
            return fail(ErrorCode::InvalidArgument, "\"" + std::string(name) + "\" is not the name of an assembly profile");
        }
        for (const auto& directory : directories()) {
            const std::filesystem::path path = directory / (std::string(name) + ".json");
            std::error_code error;
            if (std::filesystem::is_regular_file(path, error)) {
                return read(path);
            }
        }
        return fail(ErrorCode::IoError, "there is no assembly profile named \"" + std::string(name) + "\"");
    }

    // --- export --------------------------------------------------------------------

    Result<std::string> Board::placementData(const Environment& environment, const board::AssemblyProfile& profile, std::optional<bool> bottom) const {
        if (!profile.placement) {
            return fail(ErrorCode::InvalidArgument, profile.vendor + " takes no placement file");
        }
        const PlacementProfile& layout = *profile.placement;
        const Environment scoped = withBoard(*this, environment);
        const Point2d origin = placementOrigin(*this, layout.origin);
        using Unit = PlacementProfile::Unit;
        const double perUnit = layout.unit == Unit::Millimetres ? 1.0 : layout.unit == Unit::Mils ? 0.0254 : 25.4;
        const std::string suffix = !layout.unitSuffix ? "" : layout.unit == Unit::Millimetres ? "mm" : layout.unit == Unit::Mils ? "mil" : "in";
        const double scale = std::pow(10.0, layout.rotationDecimals);

        std::string out;
        if (layout.file.header) {
            std::vector<std::string> headers;
            for (const AssemblyColumn& column : layout.columns) {
                headers.push_back(column.header);
            }
            out += csvLine(headers, layout.file.delimiter);
        }
        for (const Part& part : partsOf(*this, scoped)) {
            if (part.excludedFromPositionFiles || !included(part, layout.include) || (bottom && *bottom != part.bottom)) {
                continue;
            }
            double offset = 0.0;
            for (const std::string& field : layout.offsetFields) {
                const std::optional<std::string> value = detail::footprintValue(part.values, field);
                if (!value || value->find_first_not_of(" \t") == std::string::npos) {
                    continue;
                }
                char* end = nullptr;
                offset = std::strtod(value->c_str(), &end);
                if (end == value->c_str() || std::string_view(end).find_first_not_of(" \t") != std::string_view::npos || !std::isfinite(offset)) {
                    return fail(ErrorCode::InvalidValue, part.reference + "'s " + field + " \"" + *value + "\" is not a number of degrees");
                }
                break;
            }
            double rotation = part.footprint->position().angle.degrees() + (part.bottom ? -offset : offset);
            if (part.bottom && layout.bottomRotation == PlacementProfile::BottomRotation::Negated) {
                rotation = -rotation;
            }
            rotation = std::round(rotation * scale) / scale;
            rotation -= 360.0 * std::floor((rotation - layout.rotationMin) / 360.0);
            if (rotation >= layout.rotationMin + 360.0) {
                rotation -= 360.0;
            }
            const Point2d at = part.footprint->position().position;
            std::vector<std::string> fields;
            for (const AssemblyColumn& column : layout.columns) {
                std::string value;
                if (!column.field) {
                    value = shown(column, part);
                } else if (*column.field == "designator") {
                    value = part.reference;
                } else if (*column.field == "x") {
                    value = fixed((at.x() - origin.x()) / perUnit, layout.decimals) + suffix;
                } else if (*column.field == "y") {
                    value = fixed((origin.y() - at.y()) / perUnit, layout.decimals) + suffix;
                } else if (*column.field == "rotation") {
                    value = trimmed(rotation, layout.rotationDecimals);
                } else if (*column.field == "side") {
                    value = part.bottom ? layout.bottom : layout.top;
                } else if (*column.field == "mountType") {
                    value = part.dnp ? "dnp" : part.mountType;
                }
                fields.push_back(mapped(column, std::move(value)));
            }
            out += csvLine(fields, layout.file.delimiter);
        }
        return out;
    }

    Result<std::string> Board::bomData(const Environment& environment, const board::AssemblyProfile& profile) const {
        if (!profile.bom) {
            return fail(ErrorCode::InvalidArgument, profile.vendor + " takes no BoM");
        }
        const BomProfile& layout = *profile.bom;
        const Environment scoped = withBoard(*this, environment);
        const std::vector<Part> parts = partsOf(*this, scoped);
        const auto computed = [](const AssemblyColumn& column) {
            return column.field && *column.field != "mountType";
        };

        // Footprints alike in every column the row shares, and in value and
        // footprint, share a row; parts are already in natural order.
        struct Row {
            std::vector<std::string> shared;
            const Part* first = nullptr;
            std::vector<std::string> references;
        };
        std::map<std::vector<std::string>, std::size_t> rowOf;
        std::vector<Row> rows;
        for (const Part& part : parts) {
            if (part.excludedFromBom || !included(part, layout.include)) {
                continue;
            }
            std::vector<std::string> shared;
            for (const AssemblyColumn& column : layout.columns) {
                if (computed(column)) {
                    shared.emplace_back();
                } else if (column.field) {
                    shared.push_back(mapped(column, part.dnp ? "dnp" : part.mountType));
                } else {
                    shared.push_back(mapped(column, shown(column, part)));
                }
            }
            std::vector<std::string> key = shared;
            key.push_back(part.variable("VALUE"));
            key.push_back(part.footprint->footprint.libraryId);
            const auto [found, added] = rowOf.try_emplace(std::move(key), rows.size());
            if (added) {
                rows.push_back(Row{std::move(shared), &part, {}});
            }
            rows[found->second].references.push_back(part.reference);
        }

        std::string out;
        if (layout.file.header) {
            std::vector<std::string> headers;
            for (const AssemblyColumn& column : layout.columns) {
                headers.push_back(column.header);
            }
            out += csvLine(headers, layout.file.delimiter);
        }
        std::size_t line = 0;
        for (const Row& row : rows) {
            const std::size_t most = layout.maxPerRow.value_or(row.references.size());
            for (std::size_t start = 0; start < row.references.size(); start += most) {
                const std::size_t end = std::min(row.references.size(), start + most);
                ++line;
                std::string designators;
                for (std::size_t i = start; i < end; ++i) {
                    designators += (i > start ? layout.separator : "") + row.references[i];
                }
                std::vector<std::string> fields;
                for (std::size_t c = 0; c < layout.columns.size(); ++c) {
                    const AssemblyColumn& column = layout.columns[c];
                    if (!computed(column)) {
                        fields.push_back(row.shared[c]);
                    } else if (*column.field == "designators") {
                        fields.push_back(mapped(column, designators));
                    } else if (*column.field == "quantity") {
                        fields.push_back(mapped(column, std::to_string(end - start)));
                    } else {
                        fields.push_back(mapped(column, std::to_string(line)));
                    }
                }
                out += csvLine(fields, layout.file.delimiter);
            }
        }
        return out;
    }

    namespace {

        Result<void> makeDirectory(const std::filesystem::path& directory) {
            std::error_code error;
            std::filesystem::create_directories(directory, error);
            if (error) {
                return fail(ErrorCode::IoError, "cannot create " + directory.string() + ": " + error.message());
            }
            return {};
        }

    }  // namespace

    Result<std::filesystem::path> Board::exportBom(const std::filesystem::path& directory, const Environment& environment,
                                                   const board::AssemblyProfile& profile, const std::string& baseName) const {
        if (baseName.empty()) {
            return fail(ErrorCode::InvalidArgument, "BoM export needs the board's base name");
        }
        auto text = bomData(environment, profile);
        QICAD_TRY(text);
        QICAD_TRY(makeDirectory(directory));
        const std::filesystem::path path = directory / replaceBaseName(profile.bom->file.name, baseName);
        QICAD_TRY(detail::writeFileAtomically(path, *text));
        return path;
    }

    Result<std::vector<std::filesystem::path>> Board::exportPlacement(const std::filesystem::path& directory, const Environment& environment,
                                                                      const board::AssemblyProfile& profile, const std::string& baseName) const {
        if (baseName.empty()) {
            return fail(ErrorCode::InvalidArgument, "placement export needs the board's base name");
        }
        if (!profile.placement) {
            return fail(ErrorCode::InvalidArgument, profile.vendor + " takes no placement file");
        }
        const AssemblyFile& file = profile.placement->file;
        std::vector<std::pair<std::string, std::optional<bool>>> files;
        if (file.bottomName) {
            files = {{file.name, false}, {*file.bottomName, true}};
        } else {
            files = {{file.name, std::nullopt}};
        }
        std::vector<std::pair<std::filesystem::path, std::string>> texts;
        for (const auto& [name, bottom] : files) {
            auto text = placementData(environment, profile, bottom);
            QICAD_TRY(text);
            texts.emplace_back(directory / replaceBaseName(name, baseName), std::move(*text));
        }
        QICAD_TRY(makeDirectory(directory));
        std::vector<std::filesystem::path> written;
        for (const auto& [path, text] : texts) {
            QICAD_TRY(detail::writeFileAtomically(path, text));
            written.push_back(path);
        }
        return written;
    }

#undef QICAD_TRY

}  // namespace qicad
