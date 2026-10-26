// A symbol definition, as held in symbol libraries and cached in
// schematics.  The conventions of schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embedded_files.hpp"
#include "kicad/schematic/symbol.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// A library symbol definition: `(symbol "NAME" ...)` in a symbol library,
    /// or `(symbol "LIB-ID" ...)` cached in a schematic's `lib_symbols`.
    ///
    /// The members from `jumper_pin_groups` on have layouts in the symbol-library
    /// specification and are typed in symbol libraries; in a schematic's cache
    /// they are kept verbatim in `items`.  They are written whenever present.
    class Symbol {
    public:
        Symbol() = default;

        [[nodiscard]] const std::string& lib_id() const noexcept { return lib_id_; }

        [[nodiscard]] std::string& lib_id() noexcept { return lib_id_; }

        void set_lib_id(std::string value) { lib_id_ = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& extends() const noexcept { return extends_; }

        [[nodiscard]] std::optional<std::string>& extends() noexcept { return extends_; }

        void set_extends(std::optional<std::string> value) { extends_ = std::move(value); }

        /// `(power)` or `(power global)` -> Global, `(power local)` -> Local.
        [[nodiscard]] const std::optional<schematic::PowerKind>& power() const noexcept { return power_; }

        [[nodiscard]] std::optional<schematic::PowerKind>& power() noexcept { return power_; }

        void set_power(std::optional<schematic::PowerKind> value) { power_ = std::move(value); }

        [[nodiscard]] const std::optional<schematic::PinNames>& pin_names() const noexcept { return pin_names_; }

        [[nodiscard]] std::optional<schematic::PinNames>& pin_names() noexcept { return pin_names_; }

        void set_pin_names(std::optional<schematic::PinNames> value) { pin_names_ = std::move(value); }

        [[nodiscard]] const std::optional<schematic::PinNumbers>& pin_numbers() const noexcept { return pin_numbers_; }

        [[nodiscard]] std::optional<schematic::PinNumbers>& pin_numbers() noexcept { return pin_numbers_; }

        void set_pin_numbers(std::optional<schematic::PinNumbers> value) { pin_numbers_ = std::move(value); }

        [[nodiscard]] const std::optional<schematic::BodyStyles>& body_styles() const noexcept { return body_styles_; }

        [[nodiscard]] std::optional<schematic::BodyStyles>& body_styles() noexcept { return body_styles_; }

        void set_body_styles(std::optional<schematic::BodyStyles> value) { body_styles_ = std::move(value); }

        [[nodiscard]] const std::optional<bool>& exclude_from_sim() const noexcept { return exclude_from_sim_; }

        [[nodiscard]] std::optional<bool>& exclude_from_sim() noexcept { return exclude_from_sim_; }

        void set_exclude_from_sim(std::optional<bool> value) { exclude_from_sim_ = std::move(value); }

        [[nodiscard]] const std::optional<bool>& in_bom() const noexcept { return in_bom_; }

        [[nodiscard]] std::optional<bool>& in_bom() noexcept { return in_bom_; }

        void set_in_bom(std::optional<bool> value) { in_bom_ = std::move(value); }

        [[nodiscard]] const std::optional<bool>& on_board() const noexcept { return on_board_; }

        [[nodiscard]] std::optional<bool>& on_board() noexcept { return on_board_; }

        void set_on_board(std::optional<bool> value) { on_board_ = std::move(value); }

        [[nodiscard]] const std::optional<bool>& in_pos_files() const noexcept { return in_pos_files_; }

        [[nodiscard]] std::optional<bool>& in_pos_files() noexcept { return in_pos_files_; }

        void set_in_pos_files(std::optional<bool> value) { in_pos_files_ = std::move(value); }

        [[nodiscard]] const std::optional<bool>& duplicate_pin_numbers_are_jumpers() const noexcept { return duplicate_pin_numbers_are_jumpers_; }

        [[nodiscard]] std::optional<bool>& duplicate_pin_numbers_are_jumpers() noexcept { return duplicate_pin_numbers_are_jumpers_; }

        void set_duplicate_pin_numbers_are_jumpers(std::optional<bool> value) { duplicate_pin_numbers_are_jumpers_ = std::move(value); }

        /// Properties, bodies and other children in document order.
        [[nodiscard]] const std::vector<schematic::SymbolItem>& items() const noexcept { return items_; }

        [[nodiscard]] std::vector<schematic::SymbolItem>& items() noexcept { return items_; }

        void set_items(std::vector<schematic::SymbolItem> value) { items_ = std::move(value); }

        /// `(jumper_pin_groups ("1" "2") ...)`: pins that may share a number as
        /// jumpers, one list of pin numbers per group.
        [[nodiscard]] const std::optional<std::vector<StringList>>& jumper_pin_groups() const noexcept { return jumper_pin_groups_; }

        [[nodiscard]] std::optional<std::vector<StringList>>& jumper_pin_groups() noexcept { return jumper_pin_groups_; }

        void set_jumper_pin_groups(std::optional<std::vector<StringList>> value) { jumper_pin_groups_ = std::move(value); }

        [[nodiscard]] const std::optional<schematic::AssociatedFootprints>& associated_footprints() const noexcept { return associated_footprints_; }

        [[nodiscard]] std::optional<schematic::AssociatedFootprints>& associated_footprints() noexcept { return associated_footprints_; }

        void set_associated_footprints(std::optional<schematic::AssociatedFootprints> value) { associated_footprints_ = std::move(value); }

        [[nodiscard]] const std::optional<schematic::SymbolPinMaps>& pin_maps() const noexcept { return pin_maps_; }

        [[nodiscard]] std::optional<schematic::SymbolPinMaps>& pin_maps() noexcept { return pin_maps_; }

        void set_pin_maps(std::optional<schematic::SymbolPinMaps> value) { pin_maps_ = std::move(value); }

        [[nodiscard]] const std::optional<bool>& embedded_fonts() const noexcept { return embedded_fonts_; }

        [[nodiscard]] std::optional<bool>& embedded_fonts() noexcept { return embedded_fonts_; }

        void set_embedded_fonts(std::optional<bool> value) { embedded_fonts_ = std::move(value); }

        [[nodiscard]] const std::optional<std::vector<EmbeddedFileEntry>>& embedded_files() const noexcept { return embedded_files_; }

        [[nodiscard]] std::optional<std::vector<EmbeddedFileEntry>>& embedded_files() noexcept { return embedded_files_; }

        void set_embedded_files(std::optional<std::vector<EmbeddedFileEntry>> value) { embedded_files_ = std::move(value); }

        friend bool operator==(const Symbol&, const Symbol&) = default;

    private:
        explicit Symbol(detail::Blank) {}

        std::string lib_id_;
        std::optional<std::string> extends_;
        std::optional<schematic::PowerKind> power_;
        std::optional<schematic::PinNames> pin_names_;
        std::optional<schematic::PinNumbers> pin_numbers_;
        std::optional<schematic::BodyStyles> body_styles_;
        std::optional<bool> exclude_from_sim_;
        std::optional<bool> in_bom_;
        std::optional<bool> on_board_;
        std::optional<bool> in_pos_files_;
        std::optional<bool> duplicate_pin_numbers_are_jumpers_;
        std::vector<schematic::SymbolItem> items_;
        std::optional<std::vector<StringList>> jumper_pin_groups_;
        std::optional<schematic::AssociatedFootprints> associated_footprints_;
        std::optional<schematic::SymbolPinMaps> pin_maps_;
        std::optional<bool> embedded_fonts_;
        std::optional<std::vector<EmbeddedFileEntry>> embedded_files_;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad

namespace kicad::schematic {

    /// The (unit, style) a body name encodes as `LIBRARY-ID_UNIT_STYLE`, or
    /// std::nullopt for a name that does not follow the convention.
    [[nodiscard]] std::optional<std::pair<std::int64_t, std::int64_t>> body_unit_and_style(const Symbol& symbol, const SymbolBody& body);

    /// A child of `lib_symbols`: a definition, or kept verbatim.
    using LibraryEntry = std::variant<Symbol, Comment, Unrecognized>;

}  // namespace kicad::schematic
