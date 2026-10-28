// Internal: composable, validating JSON-to-model readers.
//
// A *parser* is a callable `(ParseContext&, const Json&, const std::string&
// path) -> std::optional<T>`.  It returns std::nullopt only after reporting
// the problem through the context.  In strict mode the first report is
// fatal and parsing unwinds; in lenient mode reports are collected and
// parsing continues.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/DocumentAccess.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Json.hpp"
#include "KiCad/Geometry/Angle.hpp"

namespace kicad::detail {

    // --- paths and descriptions -------------------------------------------------

    /// JSON Pointer of member `key` inside `parent`.
    std::string childPath(std::string_view parent, std::string_view key);
    /// JSON Pointer of element `index` inside `parent`.
    std::string indexPath(std::string_view parent, std::size_t index);
    /// Human-readable location for messages.
    std::string displayPath(std::string_view path);
    /// e.g. "a string", "an integer", "null".
    std::string describe(const Json& value);

    bool isValidUtf8(std::string_view text) noexcept;
    bool isDecimalDigits(std::string_view text) noexcept;

    // --- context ----------------------------------------------------------------

    class ParseContext {
    public:
        explicit ParseContext(Validation validation) : _validation(validation) {}

        [[nodiscard]] bool lenient() const noexcept { return _validation == Validation::Lenient; }

        [[nodiscard]] bool failed() const noexcept { return _fatal.has_value(); }

        void report(ErrorCode code, std::string_view path, std::string_view detail);
        /// A problem that makes the read fail in either mode.
        void refuse(ErrorCode code, std::string_view path, std::string_view detail);
        void typeMismatch(std::string_view path, std::string_view expected, const Json& found);

        [[nodiscard]] const std::optional<Error>& fatal() const noexcept { return _fatal; }

        [[nodiscard]] std::vector<Error> takeDiagnostics() { return std::move(_diagnostics); }

    private:
        Validation _validation;
        std::optional<Error> _fatal;
        std::vector<Error> _diagnostics;
    };

    template <class P>
    using parsedT = typename std::invoke_result_t<const P&, ParseContext&, const Json&, const std::string&>::value_type;

    // --- primitive parsers -------------------------------------------------------

    struct BoolParser {
        std::optional<bool> operator()(ParseContext& ctx, const Json& value, const std::string& path) const;
    };

    struct IntegerParser {
        std::optional<std::int64_t> min;
        std::optional<std::int64_t> max;
        std::optional<std::int64_t> operator()(ParseContext& ctx, const Json& value, const std::string& path) const;
    };

    /// Accepts integer or real JSON numbers; rejects non-finite values.
    struct RealParser {
        std::optional<double> min;
        std::optional<double> max;
        std::optional<double> operator()(ParseContext& ctx, const Json& value, const std::string& path) const;
    };

    /// A number of degrees, as an angle.
    struct DegreesParser {
        std::optional<Angled> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
            const auto v = RealParser{}(ctx, value, path);
            return v ? std::optional<Angled>(Angled::degrees(*v)) : std::nullopt;
        }
    };

    enum class StringFormat {
        Any,
        NonEmpty
    };

    struct StringParser {
        StringFormat format = StringFormat::Any;
        std::optional<std::string> operator()(ParseContext& ctx, const Json& value, const std::string& path) const;
    };

    /// Any string, kept as opaque UUID text.
    struct UuidParser {
        std::optional<Uuid> operator()(ParseContext& ctx, const Json& value, const std::string& path) const;
    };

    /// Any JSON value, retained verbatim.
    struct AnyParser {
        std::optional<Json> operator()(ParseContext&, const Json& value, const std::string&) const { return value; }
    };

    /// Any JSON object, retained verbatim.
    struct AnyObjectParser {
        std::optional<Json> operator()(ParseContext& ctx, const Json& value, const std::string& path) const;
    };

    struct SeverityParser {
        std::optional<Severity> operator()(ParseContext& ctx, const Json& value, const std::string& path) const;
    };

    struct MetadataParser {
        std::optional<Metadata> operator()(ParseContext& ctx, const Json& value, const std::string& path) const;
    };

    // --- composite parsers -------------------------------------------------------

    template <class P>
    struct ArrayParser {
        P element;

        std::optional<std::vector<parsedT<P>>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
            if (!value.is_array()) {
                ctx.typeMismatch(path, "an array", value);
                return std::nullopt;
            }
            std::vector<parsedT<P>> out;
            out.reserve(value.size());
            for (std::size_t i = 0; i < value.size(); ++i) {
                auto item = element(ctx, value[i], indexPath(path, i));
                if (ctx.failed()) {
                    return std::nullopt;
                }
                if (item) {
                    out.push_back(std::move(*item));
                }
            }
            return out;
        }
    };

    template <class P>
    ArrayParser<P> arrayOf(P element) {
        return ArrayParser<P>{std::move(element)};
    }

    enum class MapKeys {
        Any,
        NonEmpty
    };

    template <class P>
    struct MapParser {
        P valueParser;
        MapKeys keys = MapKeys::Any;

        std::optional<std::map<std::string, parsedT<P>>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
            if (!value.is_object()) {
                ctx.typeMismatch(path, "an object", value);
                return std::nullopt;
            }
            std::map<std::string, parsedT<P>> out;
            for (const auto& [key, item] : value.items()) {
                const std::string itemPath = childPath(path, key);
                if (keys == MapKeys::NonEmpty && key.empty()) {
                    ctx.report(ErrorCode::InvalidValue, itemPath, "member name must not be empty");
                    if (ctx.failed()) {
                        return std::nullopt;
                    }
                    continue;
                }
                auto parsed = valueParser(ctx, item, itemPath);
                if (ctx.failed()) {
                    return std::nullopt;
                }
                if (parsed) {
                    out.emplace(key, std::move(*parsed));
                }
            }
            return out;
        }
    };

    template <class P>
    MapParser<P> mapOf(P valueParser, MapKeys keys = MapKeys::Any) {
        return MapParser<P>{std::move(valueParser), keys};
    }

    // --- objects -----------------------------------------------------------------

    /// Reads the members of one JSON object.  Members that are never claimed,
    /// and claimed members whose values are invalid (lenient mode), are returned
    /// by finish() so they can be preserved in the model's `extra`.
    class ObjectReader {
    public:
        ObjectReader(ParseContext& ctx, const Json& object, std::string path) : _ctx(ctx), _object(object), _path(std::move(path)) {}

        ObjectReader(const ObjectReader&) = delete;
        ObjectReader& operator=(const ObjectReader&) = delete;

        [[nodiscard]] ParseContext& context() noexcept { return _ctx; }

        [[nodiscard]] const std::string& path() const noexcept { return _path; }

        /// False once a required member was missing or invalid.
        [[nodiscard]] bool valid() const noexcept { return _valid; }

        void invalidate() noexcept { _valid = false; }

        template <class T, class P>
        void optional(std::string_view key, std::optional<T>& out, const P& parser) {
            const auto it = _object.find(std::string(key));
            if (it == _object.end() || _ctx.failed()) {
                return;
            }
            _claimed.emplace(key);
            auto parsed = parser(_ctx, *it, childPath(_path, key));
            if (parsed) {
                out = std::move(*parsed);
            } else {
                _rejected.emplace(key);
            }
        }

        /// A list member, empty when absent.
        template <class T, class P>
        void optional(std::string_view key, std::vector<T>& out, const P& parser) {
            std::optional<std::vector<T>> parsed;
            optional(key, parsed, parser);
            if (parsed) {
                out = std::move(*parsed);
            }
        }

        template <class T, class P>
        void required(std::string_view key, T& out, const P& parser) {
            if (_ctx.failed()) {
                return;
            }
            const auto it = _object.find(std::string(key));
            if (it == _object.end()) {
                _ctx.report(ErrorCode::MissingRequiredField, _path, "required member \"" + std::string(key) + "\" is missing");
                _valid = false;
                return;
            }
            _claimed.emplace(key);
            auto parsed = parser(_ctx, *it, childPath(_path, key));
            if (parsed) {
                out = std::move(*parsed);
            } else {
                _rejected.emplace(key);
                _valid = false;
            }
        }

        /// Claim every not-yet-claimed member whose name starts with `prefix`.
        template <class T, class P>
        void prefixed(std::string_view prefix, std::map<std::string, T>& out, const P& parser) {
            for (const auto& [key, value] : _object.items()) {
                if (_ctx.failed()) {
                    return;
                }
                if (!key.starts_with(prefix) || _claimed.contains(key)) {
                    continue;
                }
                _claimed.insert(key);
                auto parsed = parser(_ctx, value, childPath(_path, key));
                if (parsed) {
                    out.emplace(key, std::move(*parsed));
                } else {
                    _rejected.insert(key);
                }
            }
        }

        /// Claim every remaining member.
        template <class T, class P>
        void remaining(std::map<std::string, T>& out, const P& parser) {
            prefixed("", out, parser);
        }

        /// Unclaimed and rejected members, as a JSON object.
        [[nodiscard]] Json finish() const {
            Json extra = Json::object();
            for (const auto& [key, value] : _object.items()) {
                if (!_claimed.contains(key) || _rejected.contains(key)) {
                    extra[key] = value;
                }
            }
            return extra;
        }

    private:
        ParseContext& _ctx;
        const Json& _object;
        std::string _path;
        std::set<std::string, std::less<>> _claimed;
        std::set<std::string, std::less<>> _rejected;
        bool _valid = true;
    };

    /// Parser for a model struct T with an `extra` member.  `fill(reader, out)`
    /// claims the members it understands.
    template <class T, class F>
    struct ObjectParser {
        F fill;

        std::optional<T> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
            if (!value.is_object()) {
                ctx.typeMismatch(path, "an object", value);
                return std::nullopt;
            }
            T out = blank<T>();
            ObjectReader reader(ctx, value, path);
            fill(reader, out);
            if (ctx.failed() || !reader.valid()) {
                return std::nullopt;
            }
            if constexpr (requires { out.extra(); }) {
                out.extra() = reader.finish();
            } else {
                out.extra = reader.finish();
            }
            return out;
        }
    };

    template <class T, class F>
    ObjectParser<T, F> objectOf(F fill) {
        return ObjectParser<T, F>{std::move(fill)};
    }

    // --- whole documents ---------------------------------------------------------

    /// Parse JSON text (comments allowed unless `allowComments` is false).
    /// Syntax errors are returned as an Error; duplicate member names are
    /// reported through `ctx`.
    Result<Json> parseJsonText(std::string_view text, ParseContext& ctx, bool allowComments = true);

    /// As parseJsonText, keeping member order.
    Result<OrderedJson> parseOrderedJsonText(std::string_view text, ParseContext& ctx, bool allowComments = true);

}  // namespace kicad::detail
