#include "detail/writer.hpp"

#include <cmath>
#include <string>

namespace kicad::detail {

    Json encode(WriteContext& ctx, const std::string& path, Severity value) {
        switch (value) {
            case Severity::Ignore:
                return "ignore";
            case Severity::Warning:
                return "warning";
            case Severity::Error:
                return "error";
        }
        ctx.fail(ErrorCode::InvalidValue, path, "severity enumerator has no JSON representation");
        return nullptr;
    }

    Json encode(WriteContext& ctx, const std::string& path, const Meta& value) {
        ObjectWriter w(ctx, path, value.extra);
        w.optional("version", value.version);
        w.optional("filename", value.filename);
        return w.take();
    }

    Json begin_object(WriteContext& ctx, const std::string& path, const Json& extra) {
        if (extra.is_null()) {
            return Json::object();
        }
        if (!extra.is_object()) {
            ctx.fail(ErrorCode::TypeMismatch, path, "`extra` must be a JSON object, found " + describe(extra));
            return Json::object();
        }
        return extra;
    }

    namespace {

        std::optional<Error> check_value(const Json& value, const std::string& path) {
            switch (value.type()) {
                case Json::value_t::number_float:
                    if (!std::isfinite(value.get<double>())) {
                        return Error{ErrorCode::OutOfRange, display_path(path) + ": number is not finite and cannot be written as JSON"};
                    }
                    break;
                case Json::value_t::string:
                    if (!is_valid_utf8(value.get_ref<const std::string&>())) {
                        return Error{ErrorCode::InvalidEncoding, display_path(path) + ": string is not valid UTF-8"};
                    }
                    break;
                case Json::value_t::object:
                    for (const auto& [key, item] : value.items()) {
                        if (!is_valid_utf8(key)) {
                            return Error{ErrorCode::InvalidEncoding, display_path(path) + ": a member name is not valid UTF-8"};
                        }
                        if (auto error = check_value(item, child_path(path, key))) {
                            return error;
                        }
                    }
                    break;
                case Json::value_t::array:
                    for (std::size_t i = 0; i < value.size(); ++i) {
                        if (auto error = check_value(value[i], index_path(path, i))) {
                            return error;
                        }
                    }
                    break;
                case Json::value_t::binary:
                    return Error{ErrorCode::TypeMismatch, display_path(path) + ": binary values cannot be written as JSON"};
                case Json::value_t::discarded:
                    return Error{ErrorCode::TypeMismatch, display_path(path) + ": discarded value cannot be written"};
                default:
                    break;
            }
            return std::nullopt;
        }

    }  // namespace

    std::optional<Error> check_representable(const Json& document) {
        return check_value(document, "");
    }

    Result<std::string> dump_document(const Json& document, int indent) {
        try {
            std::string text = document.dump(indent, ' ', /*ensure_ascii=*/false, Json::error_handler_t::strict);
            text.push_back('\n');
            return text;
        } catch (const Json::exception& e) {
            return std::unexpected(Error{ErrorCode::InvalidEncoding, e.what()});
        }
    }

    std::optional<Error> check_write_options(const WriteOptions& options) {
        if (options.indent < -1 || options.indent > 16) {
            return Error{ErrorCode::InvalidArgument, "WriteOptions::indent must be -1 (compact) or in the range 0..16, got " + std::to_string(options.indent)};
        }
        return std::nullopt;
    }

    std::optional<Error> check_version(const std::optional<Meta>& meta, std::int64_t supported, const std::string& path, bool allow_downgrade) {
        if (!meta || !meta->version || allow_downgrade) {
            return std::nullopt;
        }
        if (*meta->version > supported) {
            return Error{
                ErrorCode::UnsupportedVersion, display_path(path) + ": schema version " + std::to_string(*meta->version) +
                                                   " is newer than the newest supported version " + std::to_string(supported) +
                                                   "; writing would discard information"};
        }
        return std::nullopt;
    }

    void stamp_root_version(Json& document, std::int64_t current, bool allow_downgrade) {
        Json& meta = document["meta"];
        if (meta.is_null()) {
            meta = Json::object();
        }
        if (!meta.is_object()) {
            return;  // Left for validation to report.
        }
        Json& version = meta["version"];
        if (version.is_null()) {
            version = current;
        } else if (allow_downgrade && version.is_number_integer() && version > Json(current)) {
            version = current;
        }
    }

}  // namespace kicad::detail
