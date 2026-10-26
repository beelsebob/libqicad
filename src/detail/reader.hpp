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

#include "detail/document_access.hpp"
#include "kicad/common.hpp"

namespace kicad::detail {

    // --- paths and descriptions -------------------------------------------------

    /// JSON Pointer of member `key` inside `parent`.
    std::string child_path(std::string_view parent, std::string_view key);
    /// JSON Pointer of element `index` inside `parent`.
    std::string index_path(std::string_view parent, std::size_t index);
    /// Human-readable location for messages.
    std::string display_path(std::string_view path);
    /// e.g. "a string", "an integer", "null".
    std::string describe(const Json& value);

    bool is_valid_utf8(std::string_view text) noexcept;
    bool is_decimal_digits(std::string_view text) noexcept;

    // --- context ----------------------------------------------------------------

    class ParseContext {
    public:
        explicit ParseContext(Validation validation) : validation_(validation) {}

        [[nodiscard]] bool lenient() const noexcept { return validation_ == Validation::Lenient; }

        [[nodiscard]] bool failed() const noexcept { return fatal_.has_value(); }

        void report(ErrorCode code, std::string_view path, std::string_view detail);
        /// A problem that makes the read fail in either mode.
        void refuse(ErrorCode code, std::string_view path, std::string_view detail);
        void type_mismatch(std::string_view path, std::string_view expected, const Json& found);

        [[nodiscard]] const std::optional<Error>& fatal() const noexcept { return fatal_; }

        [[nodiscard]] std::vector<Error> take_diagnostics() { return std::move(diagnostics_); }

    private:
        Validation validation_;
        std::optional<Error> fatal_;
        std::vector<Error> diagnostics_;
    };

    template <class P>
    using parsed_t = typename std::invoke_result_t<const P&, ParseContext&, const Json&, const std::string&>::value_type;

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

    /// Boolean or number, preserving integer vs real.
    struct ScalarParser {
        std::optional<Scalar> operator()(ParseContext& ctx, const Json& value, const std::string& path) const;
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

    struct MetaParser {
        std::optional<Meta> operator()(ParseContext& ctx, const Json& value, const std::string& path) const;
    };

    // --- composite parsers -------------------------------------------------------

    template <class P>
    struct ArrayParser {
        P element;

        std::optional<std::vector<parsed_t<P>>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
            if (!value.is_array()) {
                ctx.type_mismatch(path, "an array", value);
                return std::nullopt;
            }
            std::vector<parsed_t<P>> out;
            out.reserve(value.size());
            for (std::size_t i = 0; i < value.size(); ++i) {
                auto item = element(ctx, value[i], index_path(path, i));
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
    ArrayParser<P> array_of(P element) {
        return ArrayParser<P>{std::move(element)};
    }

    enum class MapKeys {
        Any,
        NonEmpty
    };

    template <class P>
    struct MapParser {
        P value_parser;
        MapKeys keys = MapKeys::Any;

        std::optional<std::map<std::string, parsed_t<P>>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
            if (!value.is_object()) {
                ctx.type_mismatch(path, "an object", value);
                return std::nullopt;
            }
            std::map<std::string, parsed_t<P>> out;
            for (const auto& [key, item] : value.items()) {
                const std::string item_path = child_path(path, key);
                if (keys == MapKeys::NonEmpty && key.empty()) {
                    ctx.report(ErrorCode::InvalidValue, item_path, "member name must not be empty");
                    if (ctx.failed()) {
                        return std::nullopt;
                    }
                    continue;
                }
                auto parsed = value_parser(ctx, item, item_path);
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
    MapParser<P> map_of(P value_parser, MapKeys keys = MapKeys::Any) {
        return MapParser<P>{std::move(value_parser), keys};
    }

    // --- objects -----------------------------------------------------------------

    /// Reads the members of one JSON object.  Members that are never claimed,
    /// and claimed members whose values are invalid (lenient mode), are returned
    /// by finish() so they can be preserved in the model's `extra`.
    class ObjectReader {
    public:
        ObjectReader(ParseContext& ctx, const Json& object, std::string path) : ctx_(ctx), object_(object), path_(std::move(path)) {}

        ObjectReader(const ObjectReader&) = delete;
        ObjectReader& operator=(const ObjectReader&) = delete;

        [[nodiscard]] ParseContext& context() noexcept { return ctx_; }

        [[nodiscard]] const std::string& path() const noexcept { return path_; }

        /// False once a required member was missing or invalid.
        [[nodiscard]] bool valid() const noexcept { return valid_; }

        void invalidate() noexcept { valid_ = false; }

        template <class T, class P>
        void optional(std::string_view key, std::optional<T>& out, const P& parser) {
            const auto it = object_.find(std::string(key));
            if (it == object_.end() || ctx_.failed()) {
                return;
            }
            claimed_.emplace(key);
            auto parsed = parser(ctx_, *it, child_path(path_, key));
            if (parsed) {
                out = std::move(*parsed);
            } else {
                rejected_.emplace(key);
            }
        }

        template <class T, class P>
        void required(std::string_view key, T& out, const P& parser) {
            if (ctx_.failed()) {
                return;
            }
            const auto it = object_.find(std::string(key));
            if (it == object_.end()) {
                ctx_.report(ErrorCode::MissingRequiredField, path_, "required member \"" + std::string(key) + "\" is missing");
                valid_ = false;
                return;
            }
            claimed_.emplace(key);
            auto parsed = parser(ctx_, *it, child_path(path_, key));
            if (parsed) {
                out = std::move(*parsed);
            } else {
                rejected_.emplace(key);
                valid_ = false;
            }
        }

        /// Claim every not-yet-claimed member whose name starts with `prefix`.
        template <class T, class P>
        void prefixed(std::string_view prefix, std::map<std::string, T>& out, const P& parser) {
            for (const auto& [key, value] : object_.items()) {
                if (ctx_.failed()) {
                    return;
                }
                if (!key.starts_with(prefix) || claimed_.contains(key)) {
                    continue;
                }
                claimed_.insert(key);
                auto parsed = parser(ctx_, value, child_path(path_, key));
                if (parsed) {
                    out.emplace(key, std::move(*parsed));
                } else {
                    rejected_.insert(key);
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
            for (const auto& [key, value] : object_.items()) {
                if (!claimed_.contains(key) || rejected_.contains(key)) {
                    extra[key] = value;
                }
            }
            return extra;
        }

    private:
        ParseContext& ctx_;
        const Json& object_;
        std::string path_;
        std::set<std::string, std::less<>> claimed_;
        std::set<std::string, std::less<>> rejected_;
        bool valid_ = true;
    };

    /// Parser for a model struct T with an `extra` member.  `fill(reader, out)`
    /// claims the members it understands.
    template <class T, class F>
    struct ObjectParser {
        F fill;

        std::optional<T> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
            if (!value.is_object()) {
                ctx.type_mismatch(path, "an object", value);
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
    ObjectParser<T, F> object_of(F fill) {
        return ObjectParser<T, F>{std::move(fill)};
    }

    // --- whole documents ---------------------------------------------------------

    /// Parse JSON text (comments allowed unless `allow_comments` is false).
    /// Syntax errors are returned as an Error; duplicate member names are
    /// reported through `ctx`.
    Result<Json> parse_json_text(std::string_view text, ParseContext& ctx, bool allow_comments = true);

    /// As parse_json_text, keeping member order.
    Result<OrderedJson> parse_ordered_json_text(std::string_view text, ParseContext& ctx, bool allow_comments = true);

}  // namespace kicad::detail
