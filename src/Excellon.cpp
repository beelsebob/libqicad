/// @file
/// excellon::Writer: Excellon drill files.
#include "QiCad/Excellon.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace qicad::excellon {

    namespace {

        int integerDigits(Units units) {
            return units == Units::Millimetres ? 3 : 2;
        }

        int decimalDigits(Units units) {
            return units == Units::Millimetres ? 3 : 4;
        }

        double inUnits(double millimetres, Units units) {
            return units == Units::Millimetres ? millimetres : millimetres / 25.4;
        }

        /// `value` to `decimals` places with a decimal point.
        std::string fixed(double value, int decimals) {
            char buffer[64];
            std::snprintf(buffer, sizeof buffer, "%.*f", decimals, value);
            std::string out = buffer;
            return out.starts_with("-") && std::strtod(buffer, nullptr) == 0.0 ? out.substr(1) : out;
        }

    }  // namespace

    Writer::Writer(Options options) : _options(std::move(options)) {}

    std::string Writer::number(double millimetres, Units units, ZeroFormat zeros) {
        const int decimals = decimalDigits(units);
        const double value = inUnits(millimetres, units);
        if (zeros == ZeroFormat::Decimal) {
            std::string out = fixed(value, decimals);
            // Fractional zeros that say nothing are left off, one kept after the point.
            while (out.ends_with('0') && out[out.size() - 2] != '.') {
                out.pop_back();
            }
            return out;
        }
        double scale = 1.0;
        for (int i = 0; i < decimals; ++i) {
            scale *= 10.0;
        }
        const long long units_ = std::llround(value * scale);
        const bool negative = units_ < 0;
        std::string digits = std::to_string(std::llabs(units_));
        const auto width = static_cast<std::size_t>(integerDigits(units) + decimals);
        if (digits.size() < width) {
            digits.insert(0, width - digits.size(), '0');
        }
        if (zeros == ZeroFormat::SuppressLeading) {
            const std::size_t first = digits.find_first_not_of('0');
            digits = first == std::string::npos ? "0" : digits.substr(first);
        } else if (zeros == ZeroFormat::SuppressTrailing) {
            const std::size_t last = digits.find_last_not_of('0');
            digits = last == std::string::npos ? "0" : digits.substr(0, last + 1);
        }
        return (negative && digits != "0" ? "-" : "") + digits;
    }

    int Writer::addTool(Tool tool) {
        _tools.push_back(std::move(tool));
        return static_cast<int>(_tools.size());
    }

    void Writer::select(int tool) {
        if (tool != _current) {
            _current = tool;
            _body += "T" + std::to_string(tool) + "\n";
        }
    }

    std::string Writer::xy(const Point2d& point) const {
        return "X" + number(point.x(), _options.units, _options.zeros) + "Y" + number(point.y(), _options.units, _options.zeros);
    }

    void Writer::hit(int tool, const Point2d& at) {
        select(tool);
        _body += xy(at) + "\n";
    }

    void Writer::slot(int tool, const Point2d& from, const Point2d& to) {
        select(tool);
        if (_options.slots == SlotMode::Alternate) {
            _body += xy(from) + "G85" + xy(to) + "\n";
        } else {
            _body += "G00" + xy(from) + "\nM15\nG01" + xy(to) + "\nM16\nG05\n";
        }
    }

    std::string Writer::finish() const {
        const Units units = _options.units;
        const bool metric = units == Units::Millimetres;
        std::string out = "M48\n";
        if (!_options.minimalHeader) {
            out += "; Drill file written by " + _options.generator + " on " + _options.creationDate + "\n";
            static constexpr const char* zeroNames[] = {"decimal point", "leading zeros omitted", "trailing zeros omitted", "all zeros kept"};
            out += "; Coordinates: absolute, " + std::string(metric ? "millimetres" : "inches") + ", " + std::to_string(integerDigits(units)) + ":" +
                   std::to_string(decimalDigits(units)) + ", " + zeroNames[static_cast<int>(_options.zeros)] + "\n";
            for (const auto& attribute : _options.headerAttributes) {
                out += "; #@! " + attribute + "\n";
            }
            out += "FMAT,2\n";
        }
        out += metric ? "METRIC" : "INCH";
        switch (_options.zeros) {
            case ZeroFormat::Decimal:
                break;
            case ZeroFormat::SuppressLeading:
                out += ",TZ";
                break;
            case ZeroFormat::SuppressTrailing:
            case ZeroFormat::Keep:
                out += ",LZ";
                break;
        }
        out += "\n";
        for (std::size_t i = 0; i < _tools.size(); ++i) {
            if (!_options.minimalHeader) {
                for (const auto& attribute : _tools[i].attributes) {
                    out += "; #@! " + attribute + "\n";
                }
                if (_tools[i].attributes.empty()) {
                    out += "; #@! TD\n";  // lest it take those of the tool before
                }
            }
            out += "T" + std::to_string(i + 1) + "C" + fixed(inUnits(_tools[i].diameter, units), decimalDigits(units)) + "\n";
        }
        out += "%\nG90\nG05\n";
        out += _body;
        out += "M30\n";
        return out;
    }

}  // namespace qicad::excellon
