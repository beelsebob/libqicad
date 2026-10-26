// Internal: construction of documents for reading.
#pragma once

#include "KiCad/Common.hpp"

namespace kicad::detail {

    struct DocumentAccess {
        /// A document with every member at its declared default, which a reader
        /// then fills (a public constructor may instead set up a new document).
        /// Any other type is value-initialized.
        template <class T>
        [[nodiscard]] static T blank() {
            if constexpr (requires { T(Blank{}); }) {
                return T(Blank{});
            } else {
                return T{};
            }
        }
    };

    template <class T>
    [[nodiscard]] T blank() {
        return DocumentAccess::blank<T>();
    }

}  // namespace kicad::detail
