/// @file
/// A schematic's settings by name: those of its file (`paper` and
/// `title_block`) and those of its project.
#include <array>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/Settings.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Settings.hpp"

namespace qicad {

    namespace {

        using Entry = detail::settings::DocumentSetting<Schematic>;

        /// The groups of the project a schematic reads.
        constexpr std::array<std::string_view, 4> projectRoots = {"schematic", "erc", "net_settings", "text_variables"};

        const std::vector<Entry>& table() {
            static const std::vector<Entry> all = [] {
                std::vector<Entry> out;
                detail::settings::addPageSettings(out, SettingFile::Schematic);
                return out;
            }();
            return all;
        }

    }  // namespace

    std::vector<SettingDescription> Schematic::settingDescriptions() {
        return detail::settings::descriptions<Schematic>(table(), projectRoots);
    }

    std::vector<Setting> Schematic::settings(const Project* project) const {
        return detail::settings::list<Schematic>(*this, table(), project, projectRoots);
    }

    Result<Setting> Schematic::setting(std::string_view name, const Project* project) const {
        return detail::settings::get<Schematic>(*this, table(), name, project, projectRoots);
    }

    Result<void> Schematic::setSetting(std::string_view name, const std::optional<Json>& value, Project* project) {
        return detail::settings::set<Schematic>(*this, table(), name, value, project, projectRoots);
    }

}  // namespace qicad
