// Data model of the portable KiCad project file (`*.kicad_pro`).
//
// Conventions used throughout the model:
//  * Every member the format declares optional is a std::optional; an absent
//    value has the application's default meaning and is not written.
//  * Every object carries `extra`, a JSON object holding members this library
//    does not interpret.  They are written back unchanged so that documents
//    from newer producers survive a read/write cycle.  Typed members take
//    precedence over an `extra` member of the same name when writing.
//  * Lengths are millimetres unless the member says otherwise; delays are
//    picoseconds.
#pragma once

#include <optional>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/project/board_defaults.hpp"
#include "kicad/project/board_export_settings.hpp"
#include "kicad/project/board_settings.hpp"
#include "kicad/project/board_view_settings.hpp"
#include "kicad/project/component_class_settings.hpp"
#include "kicad/project/design_settings.hpp"
#include "kicad/project/erc_settings.hpp"
#include "kicad/project/legacy_entry.hpp"
#include "kicad/project/library_settings.hpp"
#include "kicad/project/net_settings.hpp"
#include "kicad/project/pcbnew_settings.hpp"
#include "kicad/project/schematic_settings.hpp"
#include "kicad/project/tuning_profiles.hpp"
#include "kicad/project/versions.hpp"

namespace kicad {

    /// A `.kicad_pro` document.
    class Project {
    public:
        /// A new project containing what a minimal writer emits: `meta` with the
        /// current schema version, empty `text_variables`, and `net_settings`.
        Project();

        [[nodiscard]] const std::optional<Meta>& meta() const noexcept { return meta_; }

        [[nodiscard]] std::optional<Meta>& meta() noexcept { return meta_; }

        void set_meta(std::optional<Meta> value) { meta_ = std::move(value); }

        /// Legacy; retain, need not create.
        [[nodiscard]] const std::optional<std::vector<project::LegacyEntry>>& sheets() const noexcept { return sheets_; }

        [[nodiscard]] std::optional<std::vector<project::LegacyEntry>>& sheets() noexcept { return sheets_; }

        void set_sheets(std::optional<std::vector<project::LegacyEntry>> value) { sheets_ = std::move(value); }

        /// Legacy; retain, need not create.
        [[nodiscard]] const std::optional<std::vector<project::LegacyEntry>>& boards() const noexcept { return boards_; }

        [[nodiscard]] std::optional<std::vector<project::LegacyEntry>>& boards() noexcept { return boards_; }

        void set_boards(std::optional<std::vector<project::LegacyEntry>> value) { boards_ = std::move(value); }

        [[nodiscard]] const std::optional<StringMap>& text_variables() const noexcept { return text_variables_; }

        [[nodiscard]] std::optional<StringMap>& text_variables() noexcept { return text_variables_; }

        void set_text_variables(std::optional<StringMap> value) { text_variables_ = std::move(value); }

        [[nodiscard]] const std::optional<project::LibrarySettings>& libraries() const noexcept { return libraries_; }

        [[nodiscard]] std::optional<project::LibrarySettings>& libraries() noexcept { return libraries_; }

        void set_libraries(std::optional<project::LibrarySettings> value) { libraries_ = std::move(value); }

        [[nodiscard]] const std::optional<project::CvpcbSettings>& cvpcb() const noexcept { return cvpcb_; }

        [[nodiscard]] std::optional<project::CvpcbSettings>& cvpcb() noexcept { return cvpcb_; }

        void set_cvpcb(std::optional<project::CvpcbSettings> value) { cvpcb_ = std::move(value); }

        [[nodiscard]] const std::optional<project::SchematicSettings>& schematic() const noexcept { return schematic_; }

        [[nodiscard]] std::optional<project::SchematicSettings>& schematic() noexcept { return schematic_; }

        void set_schematic(std::optional<project::SchematicSettings> value) { schematic_ = std::move(value); }

        [[nodiscard]] const std::optional<project::ErcSettings>& erc() const noexcept { return erc_; }

        [[nodiscard]] std::optional<project::ErcSettings>& erc() noexcept { return erc_; }

        void set_erc(std::optional<project::ErcSettings> value) { erc_ = std::move(value); }

        [[nodiscard]] const std::optional<project::NetSettings>& net_settings() const noexcept { return net_settings_; }

        [[nodiscard]] std::optional<project::NetSettings>& net_settings() noexcept { return net_settings_; }

        void set_net_settings(std::optional<project::NetSettings> value) { net_settings_ = std::move(value); }

        [[nodiscard]] const std::optional<project::ComponentClassSettings>& component_class_settings() const noexcept { return component_class_settings_; }

        [[nodiscard]] std::optional<project::ComponentClassSettings>& component_class_settings() noexcept { return component_class_settings_; }

        void set_component_class_settings(std::optional<project::ComponentClassSettings> value) { component_class_settings_ = std::move(value); }

        [[nodiscard]] const std::optional<project::TuningProfiles>& tuning_profiles() const noexcept { return tuning_profiles_; }

        [[nodiscard]] std::optional<project::TuningProfiles>& tuning_profiles() noexcept { return tuning_profiles_; }

        void set_tuning_profiles(std::optional<project::TuningProfiles> value) { tuning_profiles_ = std::move(value); }

        /// Obsolete; retained verbatim.
        [[nodiscard]] const std::optional<Json>& time_domain_parameters() const noexcept { return time_domain_parameters_; }

        [[nodiscard]] std::optional<Json>& time_domain_parameters() noexcept { return time_domain_parameters_; }

        void set_time_domain_parameters(std::optional<Json> value) { time_domain_parameters_ = std::move(value); }

        [[nodiscard]] const std::optional<project::BoardSettings>& board() const noexcept { return board_; }

        [[nodiscard]] std::optional<project::BoardSettings>& board() noexcept { return board_; }

        void set_board(std::optional<project::BoardSettings> value) { board_ = std::move(value); }

        [[nodiscard]] const std::optional<project::PcbnewSettings>& pcbnew() const noexcept { return pcbnew_; }

        [[nodiscard]] std::optional<project::PcbnewSettings>& pcbnew() noexcept { return pcbnew_; }

        void set_pcbnew(std::optional<project::PcbnewSettings> value) { pcbnew_ = std::move(value); }

        [[nodiscard]] const Json& extra() const noexcept { return extra_; }

        [[nodiscard]] Json& extra() noexcept { return extra_; }

        void set_extra(Json value) { extra_ = std::move(value); }

        friend bool operator==(const Project&, const Project&) = default;

    private:
        explicit Project(detail::Blank) {}

        std::optional<Meta> meta_;
        std::optional<std::vector<project::LegacyEntry>> sheets_;
        std::optional<std::vector<project::LegacyEntry>> boards_;
        std::optional<StringMap> text_variables_;
        std::optional<project::LibrarySettings> libraries_;
        std::optional<project::CvpcbSettings> cvpcb_;
        std::optional<project::SchematicSettings> schematic_;
        std::optional<project::ErcSettings> erc_;
        std::optional<project::NetSettings> net_settings_;
        std::optional<project::ComponentClassSettings> component_class_settings_;
        std::optional<project::TuningProfiles> tuning_profiles_;
        std::optional<Json> time_domain_parameters_;
        std::optional<project::BoardSettings> board_;
        std::optional<project::PcbnewSettings> pcbnew_;
        Json extra_ = Json::object();

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
