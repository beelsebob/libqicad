// Internal: the overwrite policy shared by every writer, and the version
// probes for the common document layouts.
#include "detail/files.hpp"

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include "detail/paths.hpp"
#include "detail/sexpr.hpp"

namespace kicad::detail {

    namespace {

        /// An integer atom, wholly.
        std::optional<std::int64_t> integer_atom(const sexpr::Node& node) {
            if (!node.is_atom()) {
                return std::nullopt;
            }
            const std::string& text = node.atom().value;
            std::int64_t value = 0;
            const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
            if (ec != std::errc{} || end != text.data() + text.size()) {
                return std::nullopt;
            }
            return value;
        }

    }  // namespace

    std::optional<Error> existing_version_problem(const std::filesystem::path& path, std::string_view what, std::string_view kind, std::int64_t supported,
                                                  bool allow_downgrade, const VersionProbe& probe) {
        std::error_code ec;
        if (allow_downgrade || !std::filesystem::exists(path, ec)) {
            return std::nullopt;
        }
        const auto version = probe(path);
        if (!version || *version <= supported) {
            return std::nullopt;
        }
        return Error{
            ErrorCode::UnsupportedVersion, quoted(path) + ": refusing to overwrite a " + std::string(what) + " with " + std::string(kind) + " version " +
                                               std::to_string(*version) + "; the newest supported version is " + std::to_string(supported)};
    }

    std::optional<std::int64_t> json_meta_version(const std::filesystem::path& path) {
        auto text = read_file(path);
        if (!text) {
            return std::nullopt;
        }
        const Json existing = Json::parse(*text, nullptr, /*allow_exceptions=*/false, /*ignore_comments=*/true);
        if (!existing.is_object()) {
            return std::nullopt;
        }
        const auto meta = existing.find("meta");
        if (meta == existing.end() || !meta->is_object()) {
            return std::nullopt;
        }
        const auto version = meta->find("version");
        if (version == meta->end() || !version->is_number_integer()) {
            return std::nullopt;
        }
        if (version->is_number_unsigned() && version->get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return std::numeric_limits<std::int64_t>::max();
        }
        return version->get<std::int64_t>();
    }

    std::optional<std::int64_t> sexpr_root_version(const std::filesystem::path& path, std::string_view head) {
        auto text = read_file(path);
        if (!text) {
            return std::nullopt;
        }
        auto existing = sexpr::parse(*text, sexpr::ParseOptions{.allow_headless_lists = true});
        if (!existing) {
            return std::nullopt;
        }
        for (const auto& node : *existing) {
            if (!node.is_list() || node.list().head != head) {
                continue;
            }
            for (const auto& child : node.list().args) {
                if (child.is_list() && child.list().head == "version" && child.list().args.size() == 1) {
                    if (auto version = integer_atom(child.list().args[0])) {
                        return version;
                    }
                }
            }
        }
        return std::nullopt;
    }

    std::optional<Error> existing_sexpr_version_problem(const std::filesystem::path& path, std::string_view head, std::int64_t supported, std::string_view what,
                                                        bool allow_downgrade) {
        return existing_version_problem(path, what, "format", supported, allow_downgrade,
                                        [head](const std::filesystem::path& p) { return sexpr_root_version(p, head); });
    }

}  // namespace kicad::detail
