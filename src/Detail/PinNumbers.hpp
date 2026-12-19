/// @file
/// Internal: the spelling of stacked pin numbers in symbol libraries.
#pragma once

#include <string>
#include <string_view>

namespace qicad::detail {

    /// `number`, a `[...]` pin number from before stacked pins had escapes, as it is
    /// spelled now to stand for the same pins: with its backslashes quoted, and if
    /// `literal`, from before stacked pins, as the one member of a list.
    inline std::string respelledPinNumber(std::string_view number, bool literal) {
        std::string out;
        out.reserve(number.size() + 4);
        if (literal) {
            out += '[';
        }
        for (const char c : number) {
            if (c == '\\' || (literal && std::string_view("[],-").contains(c))) {
                out += '\\';
            }
            out += c;
        }
        if (literal) {
            out += ']';
        }
        return out;
    }

}  // namespace qicad::detail
