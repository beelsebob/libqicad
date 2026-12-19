/// @file
/// Writing values as JSON: see Writer.hpp.
#include "Detail/Writer.hpp"

#include <cmath>
#include <string>

namespace qicad::detail {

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

    Json encode(WriteContext& ctx, const std::string& path, const Metadata& value) {
        ObjectWriter w(ctx, path, value.extra);
        w.optional("version", value.version);
        w.optional("filename", value.filename);
        return w.take();
    }

    Json beginObject(WriteContext& ctx, const std::string& path, const Json& extra) {
        if (extra.is_null()) {
            return Json::object();
        }
        if (!extra.is_object()) {
            ctx.fail(ErrorCode::TypeMismatch, path, "`extra` must be a JSON object, found " + describe(extra));
            return Json::object();
        }
        if (ctx.unknownMembers) {
            for (const auto& [key, value] : extra.items()) {
                ctx.unknownMembers->push_back(childPath(path, key));
            }
        }
        return extra;
    }

    namespace {

        std::optional<Error> checkValue(const Json& value, const std::string& path) {
            switch (value.type()) {
                case Json::value_t::number_float:
                    if (!std::isfinite(value.get<double>())) {
                        return Error{ErrorCode::OutOfRange, displayPath(path) + ": number is not finite and cannot be written as JSON"};
                    }
                    break;
                case Json::value_t::string:
                    if (!isValidUtf8(value.get_ref<const std::string&>())) {
                        return Error{ErrorCode::InvalidEncoding, displayPath(path) + ": string is not valid UTF-8"};
                    }
                    break;
                case Json::value_t::object:
                    for (const auto& [key, item] : value.items()) {
                        if (!isValidUtf8(key)) {
                            return Error{ErrorCode::InvalidEncoding, displayPath(path) + ": a member name is not valid UTF-8"};
                        }
                        if (auto error = checkValue(item, childPath(path, key))) {
                            return error;
                        }
                    }
                    break;
                case Json::value_t::array:
                    for (std::size_t i = 0; i < value.size(); ++i) {
                        if (auto error = checkValue(value[i], indexPath(path, i))) {
                            return error;
                        }
                    }
                    break;
                case Json::value_t::binary:
                    return Error{ErrorCode::TypeMismatch, displayPath(path) + ": binary values cannot be written as JSON"};
                case Json::value_t::discarded:
                    return Error{ErrorCode::TypeMismatch, displayPath(path) + ": discarded value cannot be written"};
                default:
                    break;
            }
            return std::nullopt;
        }

    }  // namespace

    std::optional<Error> checkRepresentable(const Json& document) {
        return checkValue(document, "");
    }

    Result<std::string> dumpDocument(const Json& document, int indent) {
        try {
            std::string text = document.dump(indent, ' ', /*ensure_ascii=*/false, Json::error_handler_t::strict);
            text.push_back('\n');
            return text;
        } catch (const Json::exception& e) {
            return std::unexpected(Error{ErrorCode::InvalidEncoding, e.what()});
        }
    }

    std::optional<Error> checkWriteOptions(const WriteOptions& options) {
        if (options.indent < -1 || options.indent > 16) {
            return Error{ErrorCode::InvalidArgument, "WriteOptions::indent must be -1 (compact) or in the range 0..16, got " + std::to_string(options.indent)};
        }
        if (!std::isfinite(options.maxError)) {
            return Error{ErrorCode::InvalidArgument, "WriteOptions::maxError must be a finite length"};
        }
        return std::nullopt;
    }

    std::optional<Error> checkVersion(const std::optional<Metadata>& metadata, std::int64_t supported, const std::string& path, bool allowDowngrade) {
        if (!metadata || !metadata->version || allowDowngrade) {
            return std::nullopt;
        }
        if (*metadata->version > supported) {
            return Error{
                ErrorCode::UnsupportedVersion, displayPath(path) + ": schema version " + std::to_string(*metadata->version) +
                                                   " is newer than the newest supported version " + std::to_string(supported) +
                                                   "; writing would discard information"};
        }
        return std::nullopt;
    }

    void stampRootVersion(Json& document, std::int64_t current, bool allowDowngrade, bool upgradeVersions) {
        Json& metadata = document["meta"];
        if (metadata.is_null()) {
            metadata = Json::object();
        }
        if (!metadata.is_object()) {
            return;  // Left for validation to report.
        }
        Json& version = metadata["version"];
        const bool newer = version.is_number_integer() && version > Json(current);
        if (version.is_null() || (allowDowngrade && newer) || (upgradeVersions && !newer)) {
            version = current;
        }
    }

}  // namespace qicad::detail
