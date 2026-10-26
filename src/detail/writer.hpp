// Internal: model-to-JSON encoding helpers.
//
// Encoding never silently loses information: problems that would make the
// output unrepresentable (an `extra` that is not an object, an enumerator
// with no JSON spelling, colliding member names) are recorded in the
// WriteContext.  Value-level validation is done afterwards by re-reading the
// produced JSON with the same parsers used for reading.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "detail/reader.hpp"
#include "kicad/common.hpp"

namespace kicad::detail {

    class WriteContext {
    public:
        void fail(ErrorCode code, std::string_view path, std::string_view detail) {
            if (!error_) {
                error_ = Error{code, display_path(path) + ": " + std::string(detail)};
            }
        }

        [[nodiscard]] bool failed() const noexcept { return error_.has_value(); }

        [[nodiscard]] const std::optional<Error>& error() const noexcept { return error_; }

    private:
        std::optional<Error> error_;
    };

    // Primitive encoders.  Model-specific overloads (declared by each format's
    // writer before use) follow the same signature.
    inline Json encode(WriteContext&, const std::string&, bool value) {
        return value;
    }

    inline Json encode(WriteContext&, const std::string&, std::int64_t value) {
        return value;
    }

    inline Json encode(WriteContext&, const std::string&, double value) {
        return value;
    }

    inline Json encode(WriteContext&, const std::string&, const std::string& value) {
        return value;
    }

    inline Json encode(WriteContext&, const std::string&, const Uuid& value) {
        return value.str();
    }

    inline Json encode(WriteContext&, const std::string&, const Json& value) {
        return value;
    }

    inline Json encode(WriteContext&, const std::string&, const Scalar& value) {
        return std::visit([](const auto& v) { return Json(v); }, value);
    }

    Json encode(WriteContext& ctx, const std::string& path, Severity value);
    Json encode(WriteContext& ctx, const std::string& path, const Meta& value);

    template <class T>
    Json encode(WriteContext& ctx, const std::string& path, const std::vector<T>& values);
    template <class T>
    Json encode(WriteContext& ctx, const std::string& path, const std::map<std::string, T>& values);
    template <class T, std::size_t N>
    Json encode(WriteContext& ctx, const std::string& path, const std::array<T, N>& values);

    /// Starting point for an object: a copy of `extra`, which must be an object
    /// (null is treated as empty).
    Json begin_object(WriteContext& ctx, const std::string& path, const Json& extra);

    /// Builds one JSON object on top of the model's `extra`.
    class ObjectWriter {
    public:
        ObjectWriter(WriteContext& ctx, std::string path, const Json& extra) : ctx_(ctx), path_(std::move(path)), object_(begin_object(ctx_, path_, extra)) {}

        ObjectWriter(const ObjectWriter&) = delete;
        ObjectWriter& operator=(const ObjectWriter&) = delete;

        [[nodiscard]] WriteContext& context() noexcept { return ctx_; }

        [[nodiscard]] const std::string& path() const noexcept { return path_; }

        template <class T>
        void optional(std::string_view key, const std::optional<T>& value) {
            if (value) {
                required(key, *value);
            }
        }

        template <class T>
        void required(std::string_view key, const T& value) {
            const std::string name(key);
            object_[name] = encode(ctx_, child_path(path_, key), value);
        }

        /// Writes map entries as members of this object (prefix-keyed members).
        template <class T>
        void entries(const std::map<std::string, T>& values) {
            for (const auto& [key, value] : values) {
                object_[key] = encode(ctx_, child_path(path_, key), value);
            }
        }

        [[nodiscard]] Json take() { return std::move(object_); }

    private:
        WriteContext& ctx_;
        std::string path_;
        Json object_;
    };

    template <class T>
    Json encode(WriteContext& ctx, const std::string& path, const std::vector<T>& values) {
        Json out = Json::array();
        for (std::size_t i = 0; i < values.size(); ++i) {
            out.push_back(encode(ctx, index_path(path, i), values[i]));
        }
        return out;
    }

    template <class T>
    Json encode(WriteContext& ctx, const std::string& path, const std::map<std::string, T>& values) {
        Json out = Json::object();
        for (const auto& [key, value] : values) {
            out[key] = encode(ctx, child_path(path, key), value);
        }
        return out;
    }

    template <class T, std::size_t N>
    Json encode(WriteContext& ctx, const std::string& path, const std::array<T, N>& values) {
        Json out = Json::array();
        for (std::size_t i = 0; i < N; ++i) {
            out.push_back(encode(ctx, index_path(path, i), values[i]));
        }
        return out;
    }

    /// Checks a finished document for values JSON cannot represent: non-finite
    /// numbers and strings or member names that are not valid UTF-8.
    std::optional<Error> check_representable(const Json& document);

    /// Dump to text; `indent` must already be validated.
    Result<std::string> dump_document(const Json& document, int indent);

    /// Validate WriteOptions shared by every format.
    std::optional<Error> check_write_options(const WriteOptions& options);

    /// Root `meta.version` policy: an existing version is retained (lossless
    /// editing); a missing one is set to `current`; with `allow_downgrade`, a
    /// version newer than `current` is replaced by it.
    void stamp_root_version(Json& document, std::int64_t current, bool allow_downgrade);

    /// Check a stored schema version against the supported one.
    std::optional<Error> check_version(const std::optional<Meta>& meta, std::int64_t supported, const std::string& path, bool allow_downgrade);

}  // namespace kicad::detail
