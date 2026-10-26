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

    std::string childPath(std::string_view parent, std::string_view key) {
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

    std::string indexPath(std::string_view parent, std::size_t index) {
        std::string out(parent);
        out.push_back('/');
        out += std::to_string(index);
        return out;
    }

    std::string displayPath(std::string_view path) {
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

    bool isValidUtf8(std::string_view text) noexcept {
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

    bool isDecimalDigits(std::string_view text) noexcept {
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
        Error error{code, displayPath(path) + ": " + std::string(detail)};
        if (lenient()) {
            _diagnostics.push_back(std::move(error));
        } else if (!_fatal) {
            _fatal = std::move(error);
        }
    }

    void ParseContext::refuse(ErrorCode code, std::string_view path, std::string_view detail) {
        if (!_fatal) {
            _fatal = Error{code, displayPath(path) + ": " + std::string(detail)};
        }
    }

    void ParseContext::typeMismatch(std::string_view path, std::string_view expected, const Json& found) {
        report(ErrorCode::TypeMismatch, path, "expected " + std::string(expected) + ", found " + describe(found));
    }

    // --- primitive parsers -------------------------------------------------------

    std::optional<bool> BoolParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        if (!value.is_boolean()) {
            ctx.typeMismatch(path, "a boolean", value);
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
            ctx.typeMismatch(path, "an integer", value);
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
        std::string formatReal(double value) {
            return Json(value).dump();
        }
    }  // namespace

    std::optional<double> RealParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        if (!value.is_number()) {
            ctx.typeMismatch(path, "a number", value);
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
                range = "in the range " + formatReal(*min) + ".." + formatReal(*max);
            } else if (min) {
                range = ">= " + formatReal(*min);
            } else {
                range = "<= " + formatReal(*max);
            }
            ctx.report(ErrorCode::OutOfRange, path, "number " + formatReal(result) + " is out of range (must be " + range + ")");
            return std::nullopt;
        }
        return result;
    }

    std::optional<std::string> StringParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        if (!value.is_string()) {
            ctx.typeMismatch(path, "a string", value);
            return std::nullopt;
        }
        const auto& text = value.get_ref<const std::string&>();
        if (!isValidUtf8(text)) {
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
        ctx.typeMismatch(path, "a boolean or a number", value);
        return std::nullopt;
    }

    std::optional<Json> AnyObjectParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        if (!value.is_object()) {
            ctx.typeMismatch(path, "an object", value);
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

    std::optional<Metadata> MetadataParser::operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
        return objectOf<Metadata>([](ObjectReader& r, Metadata& m) {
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
            explicit DuplicateKeyTracker(ParseContext& ctx) : _ctx(ctx) {}

            bool operator()(int /*depth*/, typename J::parse_event_t event, J& parsed) {
                using eventT = typename J::parse_event_t;
                switch (event) {
                    case eventT::object_start:
                        _frames.push_back(Frame{.is_object = true});
                        break;
                    case eventT::array_start:
                        _frames.push_back(Frame{.is_object = false});
                        break;
                    case eventT::key: {
                        auto& top = _frames.back();
                        top.key = parsed.template get<std::string>();
                        if (!top.keys.insert(top.key).second) {
                            _ctx.report(ErrorCode::DuplicateKey, current_path(), "member name \"" + top.key + "\" appears more than once in the same object");
                        }
                        break;
                    }
                    case eventT::object_end:
                    case eventT::array_end:
                        _frames.pop_back();
                        elementDone();
                        break;
                    case eventT::value:
                        elementDone();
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

            void elementDone() {
                if (!_frames.empty() && !_frames.back().is_object) {
                    ++_frames.back().index;
                }
            }

            [[nodiscard]] std::string current_path() const {
                std::string path;
                for (const auto& frame : _frames) {
                    path = frame.is_object ? childPath(path, frame.key) : indexPath(path, frame.index);
                }
                return path;
            }

            ParseContext& _ctx;
            std::vector<Frame> _frames;
        };

        template <class J>
        Result<J> parseText(std::string_view text, ParseContext& ctx, bool allowComments) {
            DuplicateKeyTracker<J> tracker(ctx);
            try {
                J document = J::parse(text, std::ref(tracker), /*allow_exceptions=*/true,
                                      /*ignore_comments=*/allowComments);
                return document;
            } catch (const typename J::parse_error& e) {
                return std::unexpected(Error{ErrorCode::InvalidJson, e.what()});
            }
        }

    }  // namespace

    Result<Json> parseJsonText(std::string_view text, ParseContext& ctx, bool allowComments) {
        return parseText<Json>(text, ctx, allowComments);
    }

    Result<OrderedJson> parseOrderedJsonText(std::string_view text, ParseContext& ctx, bool allowComments) {
        return parseText<OrderedJson>(text, ctx, allowComments);
    }

}  // namespace kicad::detail
