/// @file
/// Internal: colours written as text in project and board settings.
#include "Detail/Colours.hpp"

#include <exception>
#include <regex>

namespace qicad::detail {

    std::optional<Color4f> parseColour(const std::string& text) {
        static const std::regex functional(R"(\s*rgba?\(\s*([0-9.]+)\s*,\s*([0-9.]+)\s*,\s*([0-9.]+)\s*(?:,\s*([0-9.]+)\s*)?\)\s*)");
        static const std::regex hex(R"(\s*#([0-9A-Fa-f]{2})([0-9A-Fa-f]{2})([0-9A-Fa-f]{2})([0-9A-Fa-f]{2})?\s*)");
        std::smatch m;
        try {
            if (std::regex_match(text, m, functional)) {
                const float alpha = m[4].matched ? std::stof(m[4].str()) : 1.0f;
                if (alpha <= 0.0f) {
                    return std::nullopt;
                }
                return Color4f(std::stof(m[1].str()), std::stof(m[2].str()), std::stof(m[3].str()), alpha);
            }
            if (std::regex_match(text, m, hex)) {
                const int alpha = m[4].matched ? std::stoi(m[4].str(), nullptr, 16) : 255;
                if (alpha == 0) {
                    return std::nullopt;
                }
                return Color4f(static_cast<float>(std::stoi(m[1].str(), nullptr, 16)), static_cast<float>(std::stoi(m[2].str(), nullptr, 16)),
                               static_cast<float>(std::stoi(m[3].str(), nullptr, 16)), static_cast<float>(alpha) / 255.0f);
            }
        } catch (const std::exception&) {}
        return std::nullopt;
    }

}  // namespace qicad::detail
