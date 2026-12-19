/// @file
/// Members of the symbol library file kept only for older files.  The
/// conventions of SymbolLibrary.hpp apply.
#pragma once

#include <optional>
#include <utility>

#include "QiCad/SymbolLibrary/LegacyHost.hpp"

namespace qicad::symbolLibrary {

    /// The legacy members of a symbol library (SymbolLibrary::_legacy()): kept
    /// as read, but not to be created by new code.
    class Legacy {
    public:
        /// The historical `host` record, as read.  It is not written: the current
        /// format identifies the producer with `generator`.
        [[nodiscard]] const std::optional<LegacyHost>& host() const noexcept { return _host; }

        /// As above, to change.
        [[nodiscard]] std::optional<LegacyHost>& host() noexcept { return _host; }

        /// Replace `host`.
        void setHost(std::optional<LegacyHost> value) { _host = std::move(value); }

        friend bool operator==(const Legacy&, const Legacy&) = default;

    private:
        std::optional<LegacyHost> _host;
    };

}  // namespace qicad::symbolLibrary
