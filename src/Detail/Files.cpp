/// @file
/// Internal: the overwrite policy shared by every writer, and the version
/// probes for the common document layouts.
#include "Detail/Files.hpp"

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include "Detail/Paths.hpp"
#include "Detail/SExpression.hpp"
#include "QiCad/Json.hpp"

namespace qicad::detail {

    namespace {

        /// An integer atom, wholly.
        std::optional<std::int64_t> integerAtom(const sexpr::Node& node) {
            if (!node.isAtom()) {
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

    std::optional<Error> existingVersionProblem(const std::filesystem::path& path, std::string_view what, std::string_view kind, std::int64_t supported,
                                                bool allowDowngrade, const VersionProbe& probe) {
        std::error_code ec;
        if (allowDowngrade || !std::filesystem::exists(path, ec)) {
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

    std::optional<std::int64_t> jsonMetadataVersion(const std::filesystem::path& path) {
        auto text = readFile(path);
        if (!text) {
            return std::nullopt;
        }
        const Json existing = Json::parse(*text, nullptr, /*allow_exceptions=*/false, /*ignore_comments=*/true);
        if (!existing.is_object()) {
            return std::nullopt;
        }
        const auto metadata = existing.find("meta");
        if (metadata == existing.end() || !metadata->is_object()) {
            return std::nullopt;
        }
        const auto version = metadata->find("version");
        if (version == metadata->end() || !version->is_number_integer()) {
            return std::nullopt;
        }
        if (version->is_number_unsigned() && version->get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return std::numeric_limits<std::int64_t>::max();
        }
        return version->get<std::int64_t>();
    }

    std::optional<std::int64_t> sexprRootVersion(const std::filesystem::path& path, std::string_view head) {
        auto text = readFile(path);
        if (!text) {
            return std::nullopt;
        }
        auto existing = sexpr::parse(*text, sexpr::ParseOptions{.allowHeadlessLists = true});
        if (!existing) {
            return std::nullopt;
        }
        for (const auto& node : *existing) {
            if (!node.isList() || node.list().head != head) {
                continue;
            }
            for (const auto& child : node.list().args) {
                if (child.isList() && child.list().head == "version" && child.list().args.size() == 1) {
                    if (auto version = integerAtom(child.list().args[0])) {
                        return version;
                    }
                }
            }
        }
        return std::nullopt;
    }

    std::optional<Error> existingSexprVersionProblem(const std::filesystem::path& path, std::string_view head, std::int64_t supported, std::string_view what,
                                                     bool allowDowngrade) {
        return existingVersionProblem(path, what, "format", supported, allowDowngrade,
                                      [head](const std::filesystem::path& p) { return sexprRootVersion(p, head); });
    }

}  // namespace qicad::detail
