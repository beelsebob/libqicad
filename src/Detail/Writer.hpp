/// @file
/// Internal: model-to-JSON encoding helpers.
///
/// Encoding never silently loses information: problems that would make the
/// output unrepresentable (an `extra` that is not an object, an enumerator
/// with no JSON spelling, colliding member names) are recorded in the
/// WriteContext.  Value-level validation is done afterwards by re-reading the
/// produced JSON with the same parsers used for reading.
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

#include "Detail/Reader.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::detail {

    /// How a document is being written, and what was found that cannot be.
    class WriteContext {
    public:
        /// When set, the path of every `extra` member `beginObject` is given is
        /// appended: a compatibility check reports those members as ones this
        /// library does not interpret (conventions, "Settings conversion to
        /// KiCad 10").
        std::vector<std::string>* unknownMembers = nullptr;

        /// Records that what is at `path` cannot be written, unless something was already.
        void fail(ErrorCode code, std::string_view path, std::string_view detail) {
            if (!_error) {
                _error = Error{code, displayPath(path) + ": " + std::string(detail)};
            }
        }

        /// Whether something cannot be written.
        [[nodiscard]] bool failed() const noexcept { return _error.has_value(); }

        /// The first thing found that cannot be written, if any.
        [[nodiscard]] const std::optional<Error>& error() const noexcept { return _error; }

    private:
        std::optional<Error> _error;
    };

    // Primitive encoders.  Model-specific overloads (declared by each format's
    // writer before use) follow the same signature.
    /// `value` as JSON.
    inline Json encode(WriteContext&, const std::string&, bool value) {
        return value;
    }

    /// `value` as JSON.
    inline Json encode(WriteContext&, const std::string&, std::int64_t value) {
        return value;
    }

    /// `value` as JSON; it must be finite.
    inline Json encode(WriteContext&, const std::string&, double value) {
        return value;
    }

    /// An angle as a number of degrees, whatever unit it is held in.
    inline Json encode(WriteContext&, const std::string&, const Angled& value) {
        return value.degrees();
    }

    /// `value` as JSON.
    inline Json encode(WriteContext&, const std::string&, const std::string& value) {
        return value;
    }

    /// `value` as JSON.
    inline Json encode(WriteContext&, const std::string&, const Uuid& value) {
        return value.str();
    }

    /// `value` itself.
    inline Json encode(WriteContext&, const std::string&, const Json& value) {
        return value;
    }

    Json encode(WriteContext& ctx, const std::string& path, Severity value);
    Json encode(WriteContext& ctx, const std::string& path, const Metadata& value);

    template <class T>
    Json encode(WriteContext& ctx, const std::string& path, const std::vector<T>& values);
    template <class T>
    Json encode(WriteContext& ctx, const std::string& path, const std::map<std::string, T>& values);
    template <class T, std::size_t N>
    Json encode(WriteContext& ctx, const std::string& path, const std::array<T, N>& values);

    /// Starting point for an object: a copy of `extra`, which must be an object
    /// (null is treated as empty).
    Json beginObject(WriteContext& ctx, const std::string& path, const Json& extra);

    /// Builds one JSON object on top of the model's `extra`.
    class ObjectWriter {
    public:
        /// A writer of the object at `path`, which starts with the members of `extra`.
        ObjectWriter(WriteContext& ctx, std::string path, const Json& extra) : _ctx(ctx), _path(std::move(path)), _object(beginObject(_ctx, _path, extra)) {}

        ObjectWriter(const ObjectWriter&) = delete;
        ObjectWriter& operator=(const ObjectWriter&) = delete;

        /// How the document is being written.
        [[nodiscard]] WriteContext& context() noexcept { return _ctx; }

        /// Where the object is.
        [[nodiscard]] const std::string& path() const noexcept { return _path; }

        /// Writes `value` as the member `key`, if there is one.
        template <class T>
        void optional(std::string_view key, const std::optional<T>& value) {
            if (value) {
                required(key, *value);
            }
        }

        /// A list is optional with an empty default: an empty one is not written.
        template <class T>
        void optional(std::string_view key, const std::vector<T>& value) {
            if (!value.empty()) {
                required(key, value);
            }
        }

        /// Writes `value` as the member `key`.
        template <class T>
        void required(std::string_view key, const T& value) {
            const std::string name(key);
            _object[name] = encode(_ctx, childPath(_path, key), value);
        }

        /// Writes map entries as members of this object (prefix-keyed members).
        template <class T>
        void entries(const std::map<std::string, T>& values) {
            for (const auto& [key, value] : values) {
                _object[key] = encode(_ctx, childPath(_path, key), value);
            }
        }

        /// Takes the object written.
        [[nodiscard]] Json take() { return std::move(_object); }

    private:
        WriteContext& _ctx;
        std::string _path;
        Json _object;
    };

    /// `values` as a JSON array.
    template <class T>
    Json encode(WriteContext& ctx, const std::string& path, const std::vector<T>& values) {
        Json out = Json::array();
        for (std::size_t i = 0; i < values.size(); ++i) {
            out.push_back(encode(ctx, indexPath(path, i), values[i]));
        }
        return out;
    }

    /// `values` as a JSON object.
    template <class T>
    Json encode(WriteContext& ctx, const std::string& path, const std::map<std::string, T>& values) {
        Json out = Json::object();
        for (const auto& [key, value] : values) {
            out[key] = encode(ctx, childPath(path, key), value);
        }
        return out;
    }

    /// `values` as a JSON array.
    template <class T, std::size_t N>
    Json encode(WriteContext& ctx, const std::string& path, const std::array<T, N>& values) {
        Json out = Json::array();
        for (std::size_t i = 0; i < N; ++i) {
            out.push_back(encode(ctx, indexPath(path, i), values[i]));
        }
        return out;
    }

    /// Checks a finished document for values JSON cannot represent: non-finite
    /// numbers and strings or member names that are not valid UTF-8.
    std::optional<Error> checkRepresentable(const Json& document);

    /// Dump to text; `indent` must already be validated.
    Result<std::string> dumpDocument(const Json& document, int indent);

    /// Validate WriteOptions shared by every format.
    std::optional<Error> checkWriteOptions(const WriteOptions& options);

    /// Root `meta.version` policy: an existing version is retained (lossless
    /// editing); a missing one is set to `current`; with `upgradeVersions`, an
    /// older one is replaced by it; with `allowDowngrade`, a version newer than
    /// `current` is replaced by it.  An upgrade never replaces a newer version.
    void stampRootVersion(Json& document, std::int64_t current, bool allowDowngrade, bool upgradeVersions);

    /// Check a stored schema version against the supported one.
    std::optional<Error> checkVersion(const std::optional<Metadata>& metadata, std::int64_t supported, const std::string& path, bool allowDowngrade);

}  // namespace qicad::detail
