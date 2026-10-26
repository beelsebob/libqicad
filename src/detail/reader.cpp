#include "detail/reader.hpp"

#include <cmath>
#include <cstddef>
#include <limits>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace kicad::detail {

    // --- paths and descriptions -------------------------------------------------

    std::string child_path(std::string_view parent, std::string_view key) {
        std::string out(parent);
        out.reserve(out.size() + key.size() + 1);
        out.push_back('/');
        for (const char ch : key) {
            if (ch == '~') {
                out += "~0";
            } else if (ch == '/') {
                out += "~1";
            } else {
                out.push_back(ch);
            }
        }
        return out;
    }

    std::string index_path(std::string_view parent, std::size_t index) {
        std::string out(parent);
        out.push_back('/');
        out += std::to_string(index);
        return out;
    }

    std::string display_path(std::string_view path) {
        if (path.empty()) {
            return "(document root)";
        }
        return std::string(path);
    }

    std::string describe(const Json& value) {
        switch (value.type()) {
            case Json::value_t::null:
                return "null";
            case Json::value_t::object:
                return "an object";
            case Json::value_t::array:
                return "an array";
            case Json::value_t::string:
                return "a string";
            case Json::value_t::boolean:
                return "a boolean";
            case Json::value_t::number_integer:
            case Json::value_t::number_unsigned:
                return "an integer";
            case Json::value_t::number_float:
                return "a real number";
            case Json::value_t::binary:
                return "binary data";
            case Json::value_t::discarded:
                return "a discarded value";
        }
        return "an unknown value";
    }

    bool is_valid_utf8(std::string_view text) noexcept {
        std::size_t i = 0;
        const std::size_t n = text.size();
        while (i < n) {
            const auto lead = static_cast<unsigned char>(text[i]);
            if (lead < 0x80) {
                ++i;
                continue;
            }
            std::size_t length = 0;
            char32_t cp = 0;
            char32_t minimum = 0;
            if ((lead & 0xE0U) == 0xC0U) {
                length = 2;
                cp = lead & 0x1FU;
                minimum = 0x80;
            } else if ((lead & 0xF0U) == 0xE0U) {
                length = 3;
                cp = lead & 0x0FU;
                minimum = 0x800;
            } else if ((lead & 0xF8U) == 0xF0U) {
                length = 4;
                cp = lead & 0x07U;
                minimum = 0x10000;
            } else {
                return false;
            }
            if (n - i < length) {
                return false;
            }
            for (std::size_t k = 1; k < length; ++k) {
                const auto cont = static_cast<unsigned char>(text[i + k]);
                if ((cont & 0xC0U) != 0x80U) {
                    return false;
                }
                cp = (cp << 6U) | (cont & 0x3FU);
            }
            if (cp < minimum || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
                return false;
            }
            i += length;
        }
        return true;
    }

    bool is_decimal_digits(std::string_view text) noexcept {
        if (text.empty()) {
            return false;
        }
        for (const char ch : text) {
            if (ch < '0' || ch > '9') {
                return false;
            }
        }
        return true;
    }

    // --- context ----------------------------------------------------------------

    void ParseContext::report(ErrorCode code, std::string_view path, std::string_view detail) {
        Error error{code, display_path(path) + ": " + std::string(detail)};
        if (lenient()) {
            diagnostics_.push_back(std::move(error));
        } else if (!fatal_) {
            fatal_ = std::move(error);
        }
    }

    void ParseContext::refuse(ErrorCode code, std::string_view path, std::string_view detail) {
        if (!fatal_) {
            fatal_ = Error{code, display_path(path) + ": " + std::string(detail)};
        }
    }

    void ParseContext::type_mismatch(std::string_view path, std::string_view expected, const Json& found) {
        report(ErrorCode::TypeMismatch, path, "expected " + std::string(expected) + ", found " + describe(found));
    }

    // --- primitive parsers -------------------------------------------------------

    std::optional<bool> BoolParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        if (!value.is_boolean()) {
            ctx.type_mismatch(path, "a boolean", value);
            return std::nullopt;
        }
        return value.get<bool>();
    }

    std::optional<std::int64_t> IntegerParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        std::int64_t result = 0;
        if (value.is_number_unsigned()) {
            const auto raw = value.get<std::uint64_t>();
            if (raw > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                ctx.report(ErrorCode::OutOfRange, path, "integer " + std::to_string(raw) + " is too large");
                return std::nullopt;
            }
            result = static_cast<std::int64_t>(raw);
        } else if (value.is_number_integer()) {
            result = value.get<std::int64_t>();
        } else {
            ctx.type_mismatch(path, "an integer", value);
            return std::nullopt;
        }
        if ((min && result < *min) || (max && result > *max)) {
            std::string range;
            if (min && max) {
                range = "in the range " + std::to_string(*min) + ".." + std::to_string(*max);
            } else if (min) {
                range = ">= " + std::to_string(*min);
            } else {
                range = "<= " + std::to_string(*max);
            }
            ctx.report(ErrorCode::OutOfRange, path, "integer " + std::to_string(result) + " is out of range (must be " + range + ")");
            return std::nullopt;
        }
        return result;
    }

    namespace {
        std::string format_real(double value) {
            return Json(value).dump();
        }
    }  // namespace

    std::optional<double> RealParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        if (!value.is_number()) {
            ctx.type_mismatch(path, "a number", value);
            return std::nullopt;
        }
        const double result = value.get<double>();
        if (!std::isfinite(result)) {
            ctx.report(ErrorCode::OutOfRange, path, "number is not finite");
            return std::nullopt;
        }
        if ((min && result < *min) || (max && result > *max)) {
            std::string range;
            if (min && max) {
                range = "in the range " + format_real(*min) + ".." + format_real(*max);
            } else if (min) {
                range = ">= " + format_real(*min);
            } else {
                range = "<= " + format_real(*max);
            }
            ctx.report(ErrorCode::OutOfRange, path, "number " + format_real(result) + " is out of range (must be " + range + ")");
            return std::nullopt;
        }
        return result;
    }

    std::optional<std::string> StringParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        if (!value.is_string()) {
            ctx.type_mismatch(path, "a string", value);
            return std::nullopt;
        }
        const auto& text = value.get_ref<const std::string&>();
        if (!is_valid_utf8(text)) {
            ctx.report(ErrorCode::InvalidEncoding, path, "string is not valid UTF-8");
            return std::nullopt;
        }
        switch (format) {
            case StringFormat::Any:
                break;
            case StringFormat::NonEmpty:
                if (text.empty()) {
                    ctx.report(ErrorCode::InvalidValue, path, "string must not be empty");
                    return std::nullopt;
                }
                break;
        }
        return text;
    }

    std::optional<Uuid> UuidParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        auto text = StringParser{}(ctx, value, path);
        if (!text) {
            return std::nullopt;
        }
        return Uuid(std::move(*text));
    }

    std::optional<Scalar> ScalarParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        if (value.is_boolean()) {
            return Scalar{value.get<bool>()};
        }
        if (value.is_number_integer()) {
            const auto integer = IntegerParser{}(ctx, value, path);
            if (!integer) {
                return std::nullopt;
            }
            return Scalar{*integer};
        }
        if (value.is_number_float()) {
            const auto real = RealParser{}(ctx, value, path);
            if (!real) {
                return std::nullopt;
            }
            return Scalar{*real};
        }
        ctx.type_mismatch(path, "a boolean or a number", value);
        return std::nullopt;
    }

    std::optional<Json> AnyObjectParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        if (!value.is_object()) {
            ctx.type_mismatch(path, "an object", value);
            return std::nullopt;
        }
        return value;
    }

    std::optional<Severity> SeverityParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        const auto text = StringParser{}(ctx, value, path);
        if (!text) {
            return std::nullopt;
        }
        if (*text == "ignore") {
            return Severity::Ignore;
        }
        if (*text == "warning") {
            return Severity::Warning;
        }
        if (*text == "error") {
            return Severity::Error;
        }
        ctx.report(ErrorCode::InvalidValue, path, "\"" + *text + "\" is not a severity (expected \"ignore\", \"warning\" or \"error\")");
        return std::nullopt;
    }

    std::optional<Meta> MetaParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        return object_of<Meta>([](ObjectReader& r, Meta& m) {
            r.optional("version", m.version, IntegerParser{});
            r.optional("filename", m.filename, StringParser{});
        })(ctx, value, path);
    }

    // --- whole documents ---------------------------------------------------------

    namespace {

        /// Tracks the position of the nlohmann SAX-style callback so duplicate
        /// member names can be reported with a JSON Pointer.
        template <class J>
        class DuplicateKeyTracker {
        public:
            explicit DuplicateKeyTracker(ParseContext& ctx) : ctx_(ctx) {}

            bool operator()(int /*depth*/, typename J::parse_event_t event, J& parsed) {
                using event_t = typename J::parse_event_t;
                switch (event) {
                    case event_t::object_start:
                        frames_.push_back(Frame{.is_object = true});
                        break;
                    case event_t::array_start:
                        frames_.push_back(Frame{.is_object = false});
                        break;
                    case event_t::key: {
                        auto& top = frames_.back();
                        top.key = parsed.template get<std::string>();
                        if (!top.keys.insert(top.key).second) {
                            ctx_.report(ErrorCode::DuplicateKey, current_path(), "member name \"" + top.key + "\" appears more than once in the same object");
                        }
                        break;
                    }
                    case event_t::object_end:
                    case event_t::array_end:
                        frames_.pop_back();
                        element_done();
                        break;
                    case event_t::value:
                        element_done();
                        break;
                }
                return true;
            }

        private:
            struct Frame {
                bool is_object = false;
                std::set<std::string> keys;
                std::string key;
                std::size_t index = 0;
            };

            void element_done() {
                if (!frames_.empty() && !frames_.back().is_object) {
                    ++frames_.back().index;
                }
            }

            [[nodiscard]] std::string current_path() const {
                std::string path;
                for (const auto& frame : frames_) {
                    path = frame.is_object ? child_path(path, frame.key) : index_path(path, frame.index);
                }
                return path;
            }

            ParseContext& ctx_;
            std::vector<Frame> frames_;
        };

        template <class J>
        Result<J> parse_text(std::string_view text, ParseContext& ctx, bool allow_comments) {
            DuplicateKeyTracker<J> tracker(ctx);
            try {
                J document = J::parse(text, std::ref(tracker), /*allow_exceptions=*/true,
                                      /*ignore_comments=*/allow_comments);
                return document;
            } catch (const typename J::parse_error& e) {
                return std::unexpected(Error{ErrorCode::InvalidJson, e.what()});
            }
        }

    }  // namespace

    Result<Json> parse_json_text(std::string_view text, ParseContext& ctx, bool allow_comments) {
        return parse_text<Json>(text, ctx, allow_comments);
    }

    Result<OrderedJson> parse_ordered_json_text(std::string_view text, ParseContext& ctx, bool allow_comments) {
        return parse_text<OrderedJson>(text, ctx, allow_comments);
    }

}  // namespace kicad::detail
