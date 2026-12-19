/// @file
/// A symbol definition, as held in symbol libraries and cached in
/// schematics.  The conventions of Schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/Schematic/Symbol.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

    /// A library symbol definition: `(symbol "NAME" ...)` in a symbol library,
    /// or `(symbol "LIB-ID" ...)` cached in a schematic's `lib_symbols`.
    ///
    /// The members from `jumper_pin_groups` on have layouts in the symbol-library
    /// specification and are typed in symbol libraries; in a schematic's cache
    /// the footprint associations and pin maps, which the schematic's own
    /// specification lists there, are typed too, and the rest kept verbatim in
    /// `items`.  They are written whenever present.
    class Symbol {
    public:
        Symbol() = default;

        /// Its library ID, `NICKNAME:NAME`, or in a library its name alone.
        [[nodiscard]] const std::string& libraryId() const noexcept { return _libraryId; }

        /// As above, to change.
        [[nodiscard]] std::string& libraryId() noexcept { return _libraryId; }

        /// Set its library ID.
        void setLibraryId(std::string value) { _libraryId = std::move(value); }

        /// The symbol of the same library it is derived from, if any.
        [[nodiscard]] const std::optional<std::string>& extends() const noexcept { return _extends; }

        /// As above, to change.
        [[nodiscard]] std::optional<std::string>& extends() noexcept { return _extends; }

        /// Set the symbol it is derived from.
        void setExtends(std::optional<std::string> value) { _extends = std::move(value); }

        /// `(power)` or `(power global)` -> Global, `(power local)` -> Local.
        [[nodiscard]] const std::optional<schematic::PowerKind>& power() const noexcept { return _power; }

        /// As above, to change.
        [[nodiscard]] std::optional<schematic::PowerKind>& power() noexcept { return _power; }

        /// Set whether it is a power symbol, and of which kind.
        void setPower(std::optional<schematic::PowerKind> value) { _power = std::move(value); }

        /// How its pins' names are shown.
        [[nodiscard]] const std::optional<schematic::PinNames>& pinNames() const noexcept { return _pinNames; }

        /// As above, to change.
        [[nodiscard]] std::optional<schematic::PinNames>& pinNames() noexcept { return _pinNames; }

        /// Set how its pins' names are shown.
        void setPinNames(std::optional<schematic::PinNames> value) { _pinNames = std::move(value); }

        /// How its pins' numbers are shown.
        [[nodiscard]] const std::optional<schematic::PinNumbers>& pinNumbers() const noexcept { return _pinNumbers; }

        /// As above, to change.
        [[nodiscard]] std::optional<schematic::PinNumbers>& pinNumbers() noexcept { return _pinNumbers; }

        /// Set how its pins' numbers are shown.
        void setPinNumbers(std::optional<schematic::PinNumbers> value) { _pinNumbers = std::move(value); }

        /// The body styles it has besides the normal one.
        [[nodiscard]] const std::optional<schematic::BodyStyles>& bodyStyles() const noexcept { return _bodyStyles; }

        /// As above, to change.
        [[nodiscard]] std::optional<schematic::BodyStyles>& bodyStyles() noexcept { return _bodyStyles; }

        /// Set the body styles it has besides the normal one.
        void setBodyStyles(std::optional<schematic::BodyStyles> value) { _bodyStyles = std::move(value); }

        /// Whether it is left out of simulation.
        [[nodiscard]] const std::optional<bool>& excludeFromSimulation() const noexcept { return _excludeFromSimulation; }

        /// As above, to change.
        [[nodiscard]] std::optional<bool>& excludeFromSimulation() noexcept { return _excludeFromSimulation; }

        /// Set whether it is left out of simulation.
        void setExcludeFromSimulation(std::optional<bool> value) { _excludeFromSimulation = std::move(value); }

        /// Whether it is in the bill of materials.
        [[nodiscard]] const std::optional<bool>& inBom() const noexcept { return _inBom; }

        /// As above, to change.
        [[nodiscard]] std::optional<bool>& inBom() noexcept { return _inBom; }

        /// Set whether it is in the bill of materials.
        void setInBom(std::optional<bool> value) { _inBom = std::move(value); }

        /// Whether it is on the board.
        [[nodiscard]] const std::optional<bool>& onBoard() const noexcept { return _onBoard; }

        /// As above, to change.
        [[nodiscard]] std::optional<bool>& onBoard() noexcept { return _onBoard; }

        /// Set whether it is on the board.
        void setOnBoard(std::optional<bool> value) { _onBoard = std::move(value); }

        /// Whether it is in position files.
        [[nodiscard]] const std::optional<bool>& inPositionFiles() const noexcept { return _inPositionFiles; }

        /// As above, to change.
        [[nodiscard]] std::optional<bool>& inPositionFiles() noexcept { return _inPositionFiles; }

        /// Set whether it is in position files.
        void setInPositionFiles(std::optional<bool> value) { _inPositionFiles = std::move(value); }

        /// Whether pins of one number are joined by the part itself.
        [[nodiscard]] const std::optional<bool>& duplicatePinNumbersAreJumpers() const noexcept { return _duplicatePinNumbersAreJumpers; }

        /// As above, to change.
        [[nodiscard]] std::optional<bool>& duplicatePinNumbersAreJumpers() noexcept { return _duplicatePinNumbersAreJumpers; }

        /// Set whether pins of one number are joined by the part itself.
        void setDuplicatePinNumbersAreJumpers(std::optional<bool> value) { _duplicatePinNumbersAreJumpers = std::move(value); }

        /// Properties, bodies and other children in document order.
        [[nodiscard]] const std::vector<schematic::SymbolItem>& items() const noexcept { return _items; }

        /// As above, to change.
        [[nodiscard]] std::vector<schematic::SymbolItem>& items() noexcept { return _items; }

        /// Replace its items.
        void setItems(std::vector<schematic::SymbolItem> value) { _items = std::move(value); }

        /// `(jumper_pin_groups ("1" "2") ...)`: pins that may share a number as
        /// jumpers, one list of pin numbers per group.
        [[nodiscard]] const std::vector<StringList>& jumperPinGroups() const noexcept { return _jumperPinGroups; }

        /// As above, to change.
        [[nodiscard]] std::vector<StringList>& jumperPinGroups() noexcept { return _jumperPinGroups; }

        /// Replace its groups of jumper pins.
        void setJumperPinGroups(std::vector<StringList> value) { _jumperPinGroups = std::move(value); }

        /// The footprints it can be given, and the pin map for each.
        [[nodiscard]] const std::optional<schematic::AssociatedFootprints>& associatedFootprints() const noexcept { return _associatedFootprints; }

        /// As above, to change.
        [[nodiscard]] std::optional<schematic::AssociatedFootprints>& associatedFootprints() noexcept { return _associatedFootprints; }

        /// Set the footprints it can be given.
        void setAssociatedFootprints(std::optional<schematic::AssociatedFootprints> value) { _associatedFootprints = std::move(value); }

        /// Its pin maps, by name, which say which pad each pin is joined to.
        [[nodiscard]] const std::optional<schematic::SymbolPinMaps>& pinMaps() const noexcept { return _pinMaps; }

        /// As above, to change.
        [[nodiscard]] std::optional<schematic::SymbolPinMaps>& pinMaps() noexcept { return _pinMaps; }

        /// Set its pin maps.
        void setPinMaps(std::optional<schematic::SymbolPinMaps> value) { _pinMaps = std::move(value); }

        /// Whether it embeds the fonts it uses.
        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return _embeddedFonts; }

        /// As above, to change.
        [[nodiscard]] std::optional<bool>& embeddedFonts() noexcept { return _embeddedFonts; }

        /// Set whether it embeds the fonts it uses.
        void setEmbeddedFonts(std::optional<bool> value) { _embeddedFonts = std::move(value); }

        /// The files embedded in it.
        [[nodiscard]] const std::vector<EmbeddedFileEntry>& embeddedFiles() const noexcept { return _embeddedFiles; }

        /// As above, to change.
        [[nodiscard]] std::vector<EmbeddedFileEntry>& embeddedFiles() noexcept { return _embeddedFiles; }

        /// Replace the files embedded in it.
        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { _embeddedFiles = std::move(value); }

        friend bool operator==(const Symbol&, const Symbol&) = default;

    private:
        explicit Symbol(detail::Blank) {}

        std::string _libraryId;
        std::optional<std::string> _extends;
        std::optional<schematic::PowerKind> _power;
        std::optional<schematic::PinNames> _pinNames;
        std::optional<schematic::PinNumbers> _pinNumbers;
        std::optional<schematic::BodyStyles> _bodyStyles;
        std::optional<bool> _excludeFromSimulation;
        std::optional<bool> _inBom;
        std::optional<bool> _onBoard;
        std::optional<bool> _inPositionFiles;
        std::optional<bool> _duplicatePinNumbersAreJumpers;
        std::vector<schematic::SymbolItem> _items;
        std::vector<StringList> _jumperPinGroups;
        std::optional<schematic::AssociatedFootprints> _associatedFootprints;
        std::optional<schematic::SymbolPinMaps> _pinMaps;
        std::optional<bool> _embeddedFonts;
        std::vector<EmbeddedFileEntry> _embeddedFiles;

        friend struct detail::DocumentAccess;
    };

}  // namespace qicad

namespace qicad::schematic {

    /// The (unit, style) a body name encodes as `ITEM-NAME_UNIT_STYLE` (the
    /// library ID without its `Lib:` nickname), or std::nullopt for a name
    /// that does not follow the convention, the full cached ID's included.
    [[nodiscard]] std::optional<std::pair<std::int64_t, std::int64_t>> bodyUnitAndStyle(const Symbol& symbol, const SymbolBody& body);

    /// A child of `lib_symbols`: a definition, or kept verbatim.
    using LibraryEntry = std::variant<Symbol, Comment, Unrecognized>;

}  // namespace qicad::schematic
