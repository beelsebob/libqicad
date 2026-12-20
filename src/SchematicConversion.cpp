/// @file
/// Schematics and symbol libraries for older KiCad releases, as `docs/KiCad
/// File-Format Conventions.md` describes under "Schematic and symbol-library
/// conversion to KiCad 10" and "Inverse conversions".
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/BoardImages.hpp"
#include "Detail/Compatibility.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/SExpression.hpp"
#include "Detail/Schematic.hpp"
#include "Detail/SchematicGraph.hpp"
#include "QiCad/Schematic/Versions.hpp"
#include "QiCad/SymbolLibrary/Versions.hpp"

namespace qicad::detail::sch {

    namespace {

        using sexpr::Atom;
        using sexpr::List;
        using sexpr::Node;

        List* childOf(List& list, std::string_view head) {
            for (auto& node : list.args) {
                if (auto* child = std::get_if<List>(&node.value); child && child->head == head) {
                    return child;
                }
            }
            return nullptr;
        }

        std::optional<std::string> textAt(const List& list, std::size_t index) {
            if (index < list.args.size() && list.args[index].isAtom()) {
                return list.args[index].atom().value;
            }
            return std::nullopt;
        }

        std::optional<double> numberAt(const List& list, std::size_t index) {
            const auto text = textAt(list, index);
            return text && sexpr::isNumber(*text) ? std::optional(std::stod(*text)) : std::nullopt;
        }

        std::optional<double> numberOf(List& list, std::string_view head) {
            const List* child = childOf(list, head);
            return child ? numberAt(*child, 0) : std::nullopt;
        }

        bool saysYes(const List& list) {
            return list.args.empty() || textAt(list, 0) == "yes";
        }

        /// `number` without the escapes of the current stacked-pin notation, or
        /// none if the older notation, without any, would take it for other pins.
        std::optional<std::string> unescapedPins(const std::string& number) {
            if (!number.starts_with('[') || !number.ends_with(']')) {
                return number;
            }
            std::string out;
            for (std::size_t i = 0; i < number.size(); ++i) {
                if (number[i] != '\\') {
                    out += number[i];
                    continue;
                }
                // Only a backslash stands for itself either way.
                if (i + 1 >= number.size() || number[i + 1] != '\\') {
                    return std::nullopt;
                }
                out += number[i++];
            }
            return out;
        }

        /// Rewrites an encoded schematic or symbol library for an older format,
        /// recording in `out` what that loses.  What the target cannot read
        /// (forms it has no place for) is left out, so that whatever the
        /// findings the file opens there; what it reads, but differently, is
        /// written as it is.  Whether the findings permit the write is the
        /// caller's to decide, through refusal().
        class Lowering {
        public:
            Lowering(std::int64_t source, std::int64_t target, bool library, Compatibility& out)
            : _source(source)
            , _target(target)
            , _library(library)
            , _out(out)
            {}

            /// Converts what is in `list`, which messages call `place`.
            void lower(List& list, const std::string& place) {
                std::erase_if(list.args, [&](Node& node) {
                    auto* child = std::get_if<List>(&node.value);
                    return child && !keeps(*child, list, place);
                });
            }

        private:
            void refuse(const std::string& place, const std::string& why) {
                _out.refused.push_back(Error{ErrorCode::ConversionRefused, place + ": " + why});
            }

            /// What to call `child`, which is in what is called `place`.
            static std::string placeOf(const List& child, const std::string& place) {
                if (child.head == "symbol" || child.head == "sheet" || child.head == "property" || child.head == "global_label" || child.head == "label" ||
                    child.head == "hierarchical_label" || child.head == "directive_label") {
                    std::string name = textAt(child, 0).value_or("");
                    for (const auto& node : child.args) {
                        if (node.isList() && node.list().head == "lib_id") {
                            name = textAt(node.list(), 0).value_or(name);
                        }
                        if (node.isList() && node.list().head == "property" && (textAt(node.list(), 0) == "Reference" || textAt(node.list(), 0) == "Sheetname")) {
                            name = textAt(node.list(), 1).value_or(name);
                        }
                    }
                    const std::string what = child.head + (name.empty() ? "" : " \"" + name + "\"");
                    return child.head == "property" ? place + ", " + what : what;
                }
                for (const auto& node : child.args) {
                    if (node.isList() && node.list().head == "uuid") {
                        return child.head + " " + textAt(node.list(), 0).value_or("");
                    }
                }
                return place;
            }

            /// Converts `child` of `parent`; false to leave it out.
            bool keeps(List& child, List& parent, const std::string& place) {
                const std::string& head = child.head;
                if (child.position.line != 0) {
                    // Kept as it was read, as this library has no name for it.
                    if (_source > _target) {
                        refuse(place, "`" + head + "` is not a form that is known here, nor is it known whether KiCad 10 has it");
                        return false;
                    }
                    return true;
                }
                if (head == "locked") {
                    if (saysYes(child)) {
                        // KiCad 10.0.0 reads no editing-lock member on schematic
                        // items, fields or groups, so removing an effective lock
                        // is a known loss of editing behavior: a lossless
                        // conversion refuses it, and a permissive one writes it
                        // with this warning.  `(locked no)` preserves the
                        // unlocked state and is omitted exactly.
                        _out.unverified.push_back(Error{
                            ErrorCode::ConversionRefused,
                            place + ": KiCad 10 reads no editing lock, and removing this one is a known loss of editing behavior"});
                    }
                    return false;
                }
                if (head == "net_chain") {
                    refuse("net_chain \"" + textAt(child, 0).value_or("") + "\"", "KiCad 10 has no net chains");
                    return false;
                }
                if (head == "start_shape" || head == "end_shape") {
                    if (textAt(child, 0) != "none") {
                        refuse(place, "KiCad 10 has no line endings");
                    }
                    return false;
                }
                if (head == "custom_property") {
                    refuse(place, "KiCad 10 has no custom properties, and it has `" + textAt(child, 0).value_or("") + "`");
                    return false;
                }
                if (head == "pin_maps" || head == "associated_footprints") {
                    if (!child.args.empty()) {
                        refuse(place, head == "pin_maps" ? "KiCad 10 has no pin maps" : "KiCad 10 has no list of a symbol's associated footprints");
                    }
                    return false;
                }
                if (head == "pin_map_override") {
                    if (!isIdentity(child)) {
                        refuse(place, "KiCad 10 has no pin maps, and the one chosen does not connect each pin to the pad of its own number");
                    }
                    return false;
                }
                if (head == "symbol_override") {
                    refuse(place, "KiCad 10 has no variants with a symbol of their own");
                    return false;
                }
                if (_library && head == "in_pos_files") {
                    // Its libraries' version is from before this; a symbol without it is in them.
                    if (!saysYes(child)) {
                        _out.unverified.push_back(
                            Error{ErrorCode::ConversionRefused, place + ": it is not documented that KiCad 10's symbol libraries can have `in_pos_files no`"});
                        return true;
                    }
                    return false;
                }
                if (head == "instances" && parent.head == "rule_area") {
                    // Only the flags that differ from the area's own are there.
                    refuse(place, "KiCad 10 has no variants of rule areas, and this one's flags differ in some");
                    return false;
                }
                if (head == "property" && parent.head == "sheet" && textAt(child, 0) == "Reference Suffix" && !textAt(child, 1).value_or("").empty()) {
                    _out.unverified.push_back(Error{
                        ErrorCode::ConversionRefused,
                        place + ": KiCad 10 shows the references with the sheet's suffix, but does not know it for one, so annotating there loses it"});
                }
                const std::string inside = placeOf(child, place);
                if (head == "pin" && parent.head == "symbol" && childOf(child, "number")) {
                    stackDisplay(child, inside);
                }
                if (head == "ellipse") {
                    if (!ellipse(child, inside)) {
                        return false;
                    }
                } else if (head == "ellipse_arc") {
                    refuse(inside, "KiCad 10 has no elliptical arcs");
                    return false;
                } else if (head == "polyline") {
                    polyline(child, inside, parent.head == "rule_area");
                } else if (head == "image") {
                    image(child, inside);
                } else if (head == "font") {
                    boldThickness(child);
                } else if ((head == "number" && parent.head == "pin") || (head == "pin" && parent.head == "symbol" && textAt(child, 1) == std::nullopt)) {
                    pinNumber(child, inside);
                }
                lower(child, inside);
                return true;
            }

            /// Whether a pin-map override connects each pin to the pad of its number,
            /// in a file where nothing has a map.
            static bool isIdentity(List& override) {
                const List* mode = childOf(override, "mode");
                if (mode && textAt(*mode, 0) == "named_map") {
                    return false;
                }
                return std::ranges::all_of(override.args, [](const Node& node) {
                    return !node.isList() || node.list().head == "mode" || (node.list().head == "edit" && textAt(node.list(), 0) == textAt(node.list(), 1));
                });
            }

            /// A circular ellipse as the circle it is; false, refused, for any
            /// other.
            bool ellipse(List& shape, const std::string& place) {
                const auto major = numberOf(shape, "major_radius");
                const auto minor = numberOf(shape, "minor_radius");
                if (!major || !minor || *major != *minor) {
                    refuse(place, "KiCad 10 has no ellipses");
                    return false;
                }
                shape.head = "circle";
                childOf(shape, "major_radius")->head = "radius";
                std::erase_if(shape.args, [](const Node& node) {
                    return node.isList() && (node.list().head == "minor_radius" || node.list().head == "rotation_angle");
                });
                return true;
            }

            /// A sheet polyline with a visible hatch has no exact conversion: KiCad
            /// 10.0.5 read the hatch spellings but rendered no hatch inside the
            /// polyline, even with the first point repeated at the end.  Elsewhere
            /// its output has not been checked, so it is unverified rather than
            /// refused.  The closing edge is then carried over, for sheet
            /// polylines only.
            void polyline(List& poly, const std::string& place, bool ruleArea) {
                if (List* fill = childOf(poly, "fill")) {
                    if (const List* type = childOf(*fill, "type")) {
                        const auto text = textAt(*type, 0);
                        if (text && (*text == "hatch" || *text == "reverse_hatch" || *text == "cross_hatch")) {
                            if (ruleArea || _library) {
                                _out.unverified.push_back(Error{
                                    ErrorCode::ConversionRefused, place + ": what KiCad 10 renders of hatch inside this kind of polyline is not checked"});
                            } else {
                                refuse(place, "KiCad 10 renders no hatch inside a polyline, so the fill cannot be reproduced");
                            }
                            return;
                        }
                    }
                }
                if (!ruleArea && !_library) {
                    closeNormalized(poly);
                }
            }

            /// Schematic format 20260803 reads a filled polyline whose list ends
            /// in two copies of the same point, given at least three, as
            /// returning to its first point instead.  The older list carries
            /// that closing edge explicitly; any other list is written as it is,
            /// so an open stroke stays open even where the fill encloses an
            /// area (conventions, "Schematic polyline closure").
            void closeNormalized(List& polyline) const {
                if (_source < schematic::versions::closedFill) {
                    return;  // The older semantics are the target's own.
                }
                List* fill = childOf(polyline, "fill");
                const List* type = fill ? childOf(*fill, "type") : nullptr;
                if (!type || textAt(*type, 0) == "none") {
                    return;
                }
                List* points = childOf(polyline, "pts");
                if (!points || points->args.size() < 3) {
                    return;
                }
                const Node& first = points->args.front();
                const Node& last = points->args.back();
                if (first.isList() && first.list().head == "xy" && last.isList() && last.list().head == "xy" &&
                    points->args[points->args.size() - 2] == last) {
                    points->args.back() = Node(first);
                }
            }

            /// How a stacked pin's number and name are drawn, which changes nothing
            /// for a pin that is of one contact, or hidden.
            void stackDisplay(List& pin, const std::string& place) {
                const List* display = childOf(pin, "number_display");
                const List* icon = childOf(pin, "stack_icon_on_name");
                if ((display && textAt(*display, 0) != "all") || (icon && saysYes(*icon))) {
                    const auto number = textAt(*childOf(pin, "number"), 0).value_or("");
                    // A library's numbers were respelled as they were read.
                    const auto contacts = pinContacts(number, _library ? symbolLibrary::versions::current : _source);
                    const List* hide = childOf(pin, "hide");
                    if (contacts && contacts->size() > 1 && !(hide && saysYes(*hide))) {
                        refuse(place, "KiCad 10 draws the stacked pin number \"" + number + "\" whole, and has no icon for a stack");
                    }
                }
                std::erase_if(pin.args, [](const Node& node) {
                    return node.isList() && (node.list().head == "number_display" || node.list().head == "stack_icon_on_name");
                });
            }

            /// KiCad 10 has no angle for an image: one turned by quarters has its
            /// picture turned instead.
            void turnImage(List& picture, const std::string& place) {
                constexpr double tolerance = 1e-6;  // degrees
                const Angled angle = Angled::degrees(numberOf(picture, "rotate").value_or(0.0));
                std::erase_if(picture.args, [](const Node& node) { return node.isList() && node.list().head == "rotate"; });
                const int turn = pictureTurn(angle);
                if (std::abs((angle - Angled::degrees(90.0 * turn)).normalisedSigned().degrees()) > tolerance) {
                    refuse(place, "KiCad 10 has no images turned by other than quarter turns");
                    return;
                }
                if (turn == 0) {
                    return;
                }
                List* data = childOf(picture, "data");
                StringList chunks;
                for (std::size_t i = 0; data && i < data->args.size(); ++i) {
                    chunks.push_back(textAt(*data, i).value_or(""));
                }
                using enum PixelChange;
                auto scale = numberOf(picture, "scale");
                if (!data || !changePixels(chunks, scale, std::array{QuarterTurn, HalfTurn, ThreeQuarterTurn}.at(static_cast<std::size_t>(turn) - 1))) {
                    refuse(place, "KiCad 10 has no turned images, and this one cannot be read to turn its picture instead");
                    return;
                }
                data->args.clear();
                for (auto& chunk : chunks) {
                    data->symbol(std::move(chunk));
                }
                if (scale) {
                    setScale(picture, *scale);
                }
            }

            static void setScale(List& picture, double value) {
                List scale("scale");
                scale.number(value);
                if (List* held = childOf(picture, "scale")) {
                    *held = std::move(scale);
                } else {
                    picture.args.insert(picture.args.begin() + 1, Node(std::move(scale)));  // after its position
                }
            }

            void image(List& picture, const std::string& place) {
                if (childOf(picture, "opacity")) {  // there only below 1
                    refuse(place, "KiCad 10 has no images that show what is behind them");
                    std::erase_if(picture.args, [](const Node& node) { return node.isList() && node.list().head == "opacity"; });
                }
                turnImage(picture, place);
                std::string base64;
                if (const List* data = childOf(picture, "data")) {
                    for (const auto& node : data->args) {
                        base64 += node.isAtom() ? node.atom().value : "";
                    }
                }
                const auto bytes = decodeBase64(base64);
                const auto resolution = bytes ? imageResolution(*bytes) : std::nullopt;
                if (!resolution) {
                    refuse(place, "its image cannot be read, so neither can the resolution its size in KiCad 10 depends on");
                    return;
                }
                const auto [corrected, old] = imagePpi(resolution);
                if (corrected == old) {
                    return;
                }
                setScale(picture, numberOf(picture, "scale").value_or(1.0) * static_cast<double>(old) / static_cast<double>(corrected));
            }

            /// The width bold text is drawn with, which the font had until format
            /// 20260826, in place of what it is 1.6 times.
            static void boldThickness(List& font) {
                const List* bold = childOf(font, "bold");
                const List* face = childOf(font, "face");
                const auto base = numberOf(font, "thickness");
                if (!base || !bold || !saysYes(*bold) || (face && textAt(*face, 0) != "KiCad Font" && textAt(*face, 0) != "Default Font")) {
                    return;
                }
                constexpr double unit = 1e-4;
                const double units = std::round(*base / unit);
                if (units <= 1) {
                    // No thickness of its own: it is drawn with that for its size.
                    std::erase_if(font.args, [](const Node& node) { return node.isList() && node.list().head == "thickness"; });
                    return;
                }
                double pen = std::round(1.6 * units);
                if (const List* size = childOf(font, "size")) {
                    const auto height = numberAt(*size, 0);
                    const auto width = numberAt(*size, 1);
                    if (height && width) {
                        pen = std::min(pen, std::round(0.25 * std::min(std::abs(*height), std::abs(*width)) / unit));
                    }
                }
                List thickness("thickness");
                thickness.number(pen / 1e4);
                *childOf(font, "thickness") = std::move(thickness);
            }

            void pinNumber(List& holder, const std::string& place) {
                const auto number = textAt(holder, 0);
                if (!number) {
                    return;
                }
                const auto plain = unescapedPins(*number);
                if (!plain) {
                    refuse(place, "the pin number \"" + *number + "\" would stand for other pins in KiCad 10");
                    return;
                }
                std::get<Atom>(holder.args[0].value).value = *plain;
            }

            std::int64_t _source;
            std::int64_t _target;
            bool _library;
            Compatibility& _out;
        };

    }  // namespace

    namespace {

        void declareVersion(List& root, std::int64_t version) {
            if (List* held = childOf(root, "version"); held && !held->args.empty() && held->args[0].isAtom()) {
                std::get<Atom>(held->args[0].value).value = std::to_string(version);
            }
        }

    }  // namespace

    void downgradeSchematic(sexpr::List& root, std::int64_t source, KiCadRelease release, Compatibility& out) {
        const std::int64_t target = formatVersions(release).schematic;
        Lowering(source, target, false, out).lower(root, "kicad_sch");
        declareVersion(root, target);
    }

    void downgradeSymbolLibrary(sexpr::List& root, std::int64_t source, KiCadRelease release, Compatibility& out) {
        const std::int64_t target = formatVersions(release).symbolLibrary;
        Lowering(source, target, true, out).lower(root, "kicad_symbol_lib");
        declareVersion(root, target);
    }

}  // namespace qicad::detail::sch

namespace qicad::detail {

    void refuseKeptForms(const sexpr::List& root, std::int64_t source, std::int64_t target, Compatibility& out) {
        if (source <= target) {
            return;
        }
        for (const auto& node : root.args) {
            if (const auto* child = std::get_if<sexpr::List>(&node.value)) {
                if (child->position.line != 0) {
                    out.refused.push_back(Error{
                        ErrorCode::ConversionRefused, "`" + child->head + "` in `" + root.head + "` is not a form that is known here (line " +
                                                          std::to_string(child->position.line) + "), nor is it known whether the release has it"});
                    continue;
                }
                refuseKeptForms(*child, source, target, out);
            }
        }
    }

    void leaveOutKeptForms(sexpr::List& root, std::int64_t source, std::int64_t target) {
        if (source <= target) {
            return;
        }
        std::erase_if(root.args, [&](sexpr::Node& node) {
            auto* child = std::get_if<sexpr::List>(&node.value);
            if (!child) {
                return false;
            }
            if (child->position.line != 0) {
                return true;
            }
            leaveOutKeptForms(*child, source, target);
            return false;
        });
    }

}  // namespace qicad::detail
