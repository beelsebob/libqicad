/// @file
/// A board as a STEP model (Board::stepData, Board::exportStep), as
/// docs/STEP Export.md describes it, with this library's differences: every
/// layer a solid of real thickness, curves kept exact, each part's touching
/// bodies united (Detail/StepFusion.cpp), and each part's material from the
/// stylesheet.  The layers' shapes are worked out here in board coordinates
/// as exact plane regions; BoardStepModels.cpp finds the footprints' models;
/// Detail/Step.cpp writes them all.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <format>
#include <functional>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <zlib.h>

#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/Fabrication.hpp"
#include "Detail/Files.hpp"
#include "Detail/Gltf.hpp"
#include "Detail/ImageMean.hpp"
#include "Detail/Layers.hpp"
#include "Detail/Logger.hpp"
#include "Detail/SolderJoints.hpp"
#include "Detail/Step.hpp"
#include "Detail/StepModels.hpp"
#include "Detail/ThreadPool.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Stylesheet.hpp"

namespace qicad {

    namespace {

        const detail::Logger exportLogger("export");

        using geo::BRep2d;
        using detail::step::Prism;
        using detail::step::Rgb;

        /// The extra outward thickness of outer pad copper (docs/STEP Export.md).
        constexpr double extraPad = 0.005;
        /// The least total dielectric thickness taken as given (docs/STEP Export.md).
        constexpr double thinnestBoard = 0.01;
        /// What a too-thin board is taken to be (docs/STEP Export.md).
        constexpr double fallbackThickness = 1.6;
        /// A foil's thickness where the stackup gives none: this library's choice.
        constexpr double defaultFoil = 0.035;
        /// The solder mask's thickness where neither the stylesheet nor the stackup gives
        /// one: the user's choice, thicker than KiCad's surfaces.
        constexpr double defaultMaskThickness = 0.02;

        // --- heights --------------------------------------------------------------

        /// One dielectric of the stackup, and where it lies.
        struct Dielectric {
            std::string name;
            /// The copper layers above and below it.
            std::string above;
            std::string below;
            bool prepreg = false;
            std::optional<std::string> colour;
            double bottom = 0.0;
            double top = 0.0;
        };

        /// Where each body lies along z: z = 0 the dielectrics' back face.
        struct Heights {
            /// Each copper layer's foil, by position in the stack: its bottom and top.
            std::vector<std::pair<double, double>> foils;
            /// The dielectric an inner foil is sunk into, by position in the stack.
            std::vector<std::optional<std::size_t>> hosts;
            std::vector<Dielectric> dielectrics;
            /// The dielectrics' total thickness: the front face.
            double board = 0.0;
            /// Stackup colours of the masks and silkscreens, by layer name.
            std::map<std::string, std::string> colours;
        };

        Heights heightsOf(const Board& board, const std::vector<std::string>& stack) {
            Heights out;
            out.foils.assign(stack.size(), {0.0, 0.0});
            out.hosts.assign(stack.size(), std::nullopt);
            const board::Stackup stackup = detail::effectiveStackup(board, stack);
            const auto position = [&](const std::string& name) -> std::optional<std::size_t> {
                const auto found = std::ranges::find(stack, name);
                return found == stack.end() ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(found - stack.begin()));
            };
            std::vector<double> thickness(stack.size(), defaultFoil);
            std::vector<bool> placed(stack.size(), false);
            // Up from the back: foils at the planes between dielectrics.
            double z = 0.0;
            std::optional<std::size_t> below;
            std::vector<std::size_t> waiting;  // inner foils sunk into the next dielectric up
            std::string lastCopper = stack.empty() ? std::string() : stack.back();
            std::vector<std::size_t> awaiting;  // dielectrics with no copper above yet
            for (auto layer = stackup.layers.rbegin(); layer != stackup.layers.rend(); ++layer) {
                if (!detail::stackupBody(*layer)) {
                    if (layer->properties.color && !layer->properties.color->empty()) {
                        out.colours[layer->name] = *layer->properties.color;
                    }
                    continue;
                }
                if (const auto k = position(layer->name)) {
                    for (const std::size_t d : awaiting) {
                        out.dielectrics[d].above = layer->name;
                    }
                    awaiting.clear();
                    lastCopper = layer->name;
                    const double t = detail::stackupThickness(*layer).value_or(defaultFoil);
                    thickness[*k] = t > 0.0 ? t : defaultFoil;
                    placed[*k] = true;
                    if (*k == 0 || *k + 1 == stack.size()) {
                        continue;  // the outer foils, placed once the total is known
                    }
                    if (below && out.dielectrics[*below].prepreg) {
                        out.foils[*k] = {z - thickness[*k], z};
                        out.hosts[*k] = below;
                    } else {
                        out.foils[*k] = {z, z + thickness[*k]};
                        waiting.push_back(*k);
                    }
                    continue;
                }
                if (layer->type && *layer->type == "copper") {
                    continue;  // a copper layer the board does not have
                }
                Dielectric dielectric;
                dielectric.name = layer->name;
                dielectric.below = lastCopper;
                awaiting.push_back(out.dielectrics.size());
                dielectric.prepreg = layer->insulator() == board::InsulatorType::Prepreg;
                dielectric.colour = layer->properties.color;
                dielectric.bottom = z;
                z += std::max(detail::stackupThickness(*layer).value_or(0.0), 0.0);
                dielectric.top = z;
                below = out.dielectrics.size();
                for (const std::size_t k : waiting) {
                    out.hosts[k] = below;
                }
                waiting.clear();
                out.dielectrics.push_back(std::move(dielectric));
            }
            for (const std::size_t d : awaiting) {
                out.dielectrics[d].above = stack.empty() ? std::string() : stack.front();
            }
            if (z < thinnestBoard) {
                // Too thin to be a board: one core of the fallback thickness,
                // the inner foils spread through it.
                z = fallbackThickness;
                out.dielectrics = {Dielectric{"dielectric 1", stack.empty() ? "" : stack.front(), stack.empty() ? "" : stack.back(), false, std::nullopt, 0.0, z}};
                for (std::size_t k = 1; k + 1 < stack.size(); ++k) {
                    const double plane = z * static_cast<double>(stack.size() - 1 - k) / static_cast<double>(stack.size() - 1);
                    out.foils[k] = {plane - thickness[k] / 2.0, plane + thickness[k] / 2.0};
                    out.hosts[k] = 0;
                }
            } else {
                for (std::size_t k = 1; k + 1 < stack.size(); ++k) {
                    if (!placed[k] || std::ranges::find(waiting, k) != waiting.end()) {
                        // Not in the stackup, or above every dielectric: in the middle.
                        out.foils[k] = {z / 2.0 - thickness[k] / 2.0, z / 2.0 + thickness[k] / 2.0};
                        out.hosts[k] = out.dielectrics.empty() ? std::nullopt : std::optional<std::size_t>(out.dielectrics.size() / 2);
                    }
                }
            }
            out.board = z;
            if (!stack.empty()) {
                out.foils.front() = {z, z + thickness.front()};
                out.foils.back() = {-thickness.back(), 0.0};
            }
            return out;
        }

        // --- surface finish ---------------------------------------------------------

        /// One layer of a copper finish, the lowest first.
        struct FinishLayer {
            /// What it is, as body names show it (`Nickel`); empty for a
            /// finish of one layer named for the finish.
            std::string name;
            Material3d material;
            double thickness = 0.0;
        };

        /// A metal (or coating) of a finish: `name`, `density` in g/cm³, its
        /// colour, how rough and how metallic, `thickness` in millimetres.
        FinishLayer finishMetal(std::string name, double density, Color4f colour, double roughness, double metallic, double thickness) {
            PbrAppearance look;
            look.albedo = colour;
            look.roughness = roughness;
            look.metallic = metallic;
            Material3d material;
            material.appearance = look;
            material.material = name;
            material.density = density;
            material.thickness = thickness;
            return {std::move(name), std::move(material), thickness};
        }

        /// The layers a stackup's `copper_finish` names, by this library's own
        /// figures (typical of the industry; the formats give none): none for
        /// `None`, and an empty list's absence (std::nullopt) for a name it
        /// does not know, whose finish is the stylesheet's one layer.
        std::optional<std::vector<FinishLayer>> finishOf(const std::string& given) {
            std::string key;
            for (const char letter : given) {
                if (const auto c = static_cast<unsigned char>(letter); std::isalnum(c)) {
                    key += static_cast<char>(std::tolower(c));
                }
            }
            const auto nickel = [](double t) { return finishMetal("Nickel", 8.9, Color4f(190, 186, 176, 1.0f), 0.3, 1.0, t); };
            const auto gold = [](double t) { return finishMetal("Gold", 19.3, Color4f(255, 200, 80, 1.0f), 0.15, 1.0, t); };
            const auto palladium = [](double t) { return finishMetal("Palladium", 12.0, Color4f(206, 204, 198, 1.0f), 0.25, 1.0, t); };
            const auto solder = [](std::string name, double density) { return finishMetal(std::move(name), density, Color4f(200, 200, 205, 1.0f), 0.3, 1.0, 0.01); };
            if (key == "none") {
                return std::vector<FinishLayer>{};
            }
            if (key == "enig" || key == "immersiongold") {
                return std::vector<FinishLayer>{nickel(0.005), gold(0.00008)};
            }
            if (key == "enepig") {
                return std::vector<FinishLayer>{nickel(0.005), palladium(0.0002), gold(0.00005)};
            }
            if (key == "hardgold") {
                return std::vector<FinishLayer>{nickel(0.005), gold(0.001)};
            }
            if (key == "immersionnickel") {
                return std::vector<FinishLayer>{nickel(0.005)};
            }
            if (key == "halsnpb" || key == "haslsnpb" || key == "hasltinlead") {
                return std::vector<FinishLayer>{solder("Tin-lead solder", 8.4)};
            }
            if (key == "hal" || key == "hasl" || key == "halleadfree" || key == "haslleadfree") {
                return std::vector<FinishLayer>{solder("Lead-free solder", 7.3)};
            }
            if (key == "immersionsilver") {
                return std::vector<FinishLayer>{finishMetal("Silver", 10.49, Color4f(220, 220, 225, 1.0f), 0.2, 1.0, 0.0002)};
            }
            if (key == "immersiontin") {
                return std::vector<FinishLayer>{finishMetal("Tin", 7.3, Color4f(210, 210, 210, 1.0f), 0.35, 1.0, 0.001)};
            }
            if (key == "osp" || key == "htosp") {
                return std::vector<FinishLayer>{finishMetal("OSP", 1.2, Color4f(196, 128, 72, 0.6f), 0.3, 0.0, 0.0003)};
            }
            return std::nullopt;
        }

        // --- appearance -------------------------------------------------------------

        /// A stackup colour: `#RRGGBB[AA]`, or a common name with this library's own values.
        std::optional<Color4f> stackupColour(const std::string& text) {
            if (text.size() >= 7 && text.front() == '#') {
                try {
                    const auto byte = [&](std::size_t at) { return static_cast<float>(std::stoi(text.substr(at, 2), nullptr, 16)); };
                    return Color4f(byte(1), byte(3), byte(5), text.size() >= 9 ? byte(7) / 255.0f : 1.0f);
                } catch (const std::exception&) {
                    return std::nullopt;
                }
            }
            std::string lower;
            for (const char c : text) {
                lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            // Our own values: the formats give none.
            static const std::pair<std::string_view, Color4f> names[] = {
                {"green", Color4f(20, 100, 40, 0.9f)},   {"red", Color4f(170, 30, 30, 0.9f)},
                {"blue", Color4f(25, 55, 150, 0.9f)},    {"purple", Color4f(90, 35, 120, 0.9f)},
                {"black", Color4f(20, 20, 20, 0.95f)},   {"white", Color4f(240, 240, 240, 0.95f)},
                {"yellow", Color4f(220, 190, 40, 0.9f)}, {"fr4", Color4f(194, 178, 128, 1.0f)},
                {"polyimide", Color4f(200, 120, 30, 0.9f)},
            };
            for (const auto& [name, colour] : names) {
                if (lower.find(name) != std::string::npos) {
                    return colour;
                }
            }
            return std::nullopt;
        }

        /// A colour source's sRGB colour and alpha, an image's mean.
        Result<std::array<double, 4>> colourOf(const ColourSource& source) {
            if (const auto* colour = std::get_if<Color4f>(&source)) {
                return std::array<double, 4>{(*colour)[0] / 255.0, (*colour)[1] / 255.0, (*colour)[2] / 255.0, (*colour)[3]};
            }
            auto mean = detail::imageMean(std::get<TextureMap>(source).file, detail::ImageChannels::Colour);
            if (!mean) {
                return std::unexpected(mean.error());
            }
            return std::array<double, 4>{detail::linearToSrgb((*mean)[0]), detail::linearToSrgb((*mean)[1]), detail::linearToSrgb((*mean)[2]), (*mean)[3]};
        }

        /// A value source's value, an image's mean.
        Result<double> valueOf(const ValueSource& source) {
            if (const auto* value = std::get_if<double>(&source)) {
                return *value;
            }
            auto mean = detail::imageMean(std::get<TextureMap>(source).file, detail::ImageChannels::Linear);
            if (!mean) {
                return std::unexpected(mean.error());
            }
            return (*mean)[0];
        }

        double luminance(const std::array<double, 4>& c) { return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]; }

        /// `material`'s appearance in ISO 10303-46 terms, `stackup` the
        /// stackup's colour for the part if it gives one.
        Result<detail::step::Appearance> appearanceOf(const Material3d& material, const std::optional<std::string>& stackup) {
            detail::step::Appearance out;
            std::optional<Color4f> board;
            if (material.stackupColour && stackup) {
                board = stackupColour(*stackup);
            }
            if (const auto* pbr = std::get_if<PbrAppearance>(&material.appearance)) {
                auto albedo = board ? colourOf(ColourSource(*board)) : colourOf(pbr->albedo);
                auto roughness = valueOf(pbr->roughness);
                auto metallic = valueOf(pbr->metallic);
                if (!albedo || !roughness || !metallic) {
                    return std::unexpected(!albedo ? albedo.error() : !roughness ? roughness.error() : metallic.error());
                }
                const auto& c = *albedo;
                const double m = std::clamp(*metallic, 0.0, 1.0);
                const double r = std::clamp(*roughness, 0.01, 1.0);
                out.colour = {c[0], c[1], c[2]};
                out.transparency = 1.0 - c[3];
                out.diffuse = 1.0 - m;
                out.ambient = out.diffuse;
                out.specular = 1.0;
                out.specularColour = {0.04 + (c[0] - 0.04) * m, 0.04 + (c[1] - 0.04) * m, 0.04 + (c[2] - 0.04) * m};
                out.specularExponent = std::min(2.0 / std::pow(r, 4.0) - 2.0, 1e4);
                return out;
            }
            const auto& phong = std::get<PhongAppearance>(material.appearance);
            auto diffuse = board ? colourOf(ColourSource(*board)) : colourOf(phong.diffuse);
            auto ambient = colourOf(phong.ambient);
            auto specular = colourOf(phong.specular);
            if (!diffuse || !ambient || !specular) {
                return std::unexpected(!diffuse ? diffuse.error() : !ambient ? ambient.error() : specular.error());
            }
            const auto& d = *diffuse;
            out.colour = {d[0], d[1], d[2]};
            out.transparency = 1.0 - d[3];
            out.diffuse = 1.0;
            out.ambient = luminance(d) > 0.0 ? std::clamp(luminance(*ambient) / luminance(d), 0.0, 1.0) : 0.0;
            out.specular = luminance(*specular) > 0.0 ? 1.0 : 0.0;
            out.specularColour = {(*specular)[0], (*specular)[1], (*specular)[2]};
            out.specularExponent = phong.specularPower;
            return out;
        }

        /// `material`'s appearance as a metallic, rough surface, `stackup` the
        /// stackup's colour for the part if it gives one.  A Phong appearance
        /// is its diffuse colour, not metallic, as rough as a Blinn-Phong
        /// highlight of its power is broad (the inverse of appearanceOf()'s).
        Result<detail::step::Pbr> pbrOf(const Material3d& material, const std::optional<std::string>& stackup) {
            detail::step::Pbr out;
            std::optional<Color4f> board;
            if (material.stackupColour && stackup) {
                board = stackupColour(*stackup);
            }
            if (const auto* pbr = std::get_if<PbrAppearance>(&material.appearance)) {
                auto albedo = board ? colourOf(ColourSource(*board)) : colourOf(pbr->albedo);
                auto roughness = valueOf(pbr->roughness);
                auto metallic = valueOf(pbr->metallic);
                if (!albedo || !roughness || !metallic) {
                    return std::unexpected(!albedo ? albedo.error() : !roughness ? roughness.error() : metallic.error());
                }
                out.albedo = {(*albedo)[0], (*albedo)[1], (*albedo)[2]};
                out.alpha = std::clamp((*albedo)[3], 0.0, 1.0);
                out.roughness = std::clamp(*roughness, 0.0, 1.0);
                out.metallic = std::clamp(*metallic, 0.0, 1.0);
                return out;
            }
            const auto& phong = std::get<PhongAppearance>(material.appearance);
            auto diffuse = board ? colourOf(ColourSource(*board)) : colourOf(phong.diffuse);
            if (!diffuse) {
                return std::unexpected(diffuse.error());
            }
            out.albedo = {(*diffuse)[0], (*diffuse)[1], (*diffuse)[2]};
            out.alpha = std::clamp((*diffuse)[3], 0.0, 1.0);
            out.metallic = 0.0;
            out.roughness = std::clamp(std::pow(2.0 / (std::max(phong.specularPower, 0.0) + 2.0), 0.25), 0.0, 1.0);
            return out;
        }

        /// The images `material` takes its look from, `stackup` the stackup's
        /// colour for the part if it gives one (replacing an albedo or diffuse
        /// image as pbrOf() replaces its colour), and its surface's detail;
        /// none when it takes neither.
        std::optional<detail::step::Textures> texturesOf(const Material3d& material, const std::optional<std::string>& stackup) {
            const bool board = material.stackupColour && stackup && stackupColour(*stackup);
            detail::step::Textures out;
            out.size = material.textureSize.value_or(Material3d::defaultTextureSize);
            const auto image = [](const auto& source) -> std::optional<std::filesystem::path> {
                if (const auto* texture = std::get_if<TextureMap>(&source)) {
                    return texture->file;
                }
                return std::nullopt;
            };
            if (const auto* pbr = std::get_if<PbrAppearance>(&material.appearance)) {
                if (!board) {
                    out.albedo = image(pbr->albedo);
                }
                out.roughness = image(pbr->roughness);
                out.metallic = image(pbr->metallic);
                out.height = image(pbr->height);
                if (pbr->normal) {
                    out.normal = pbr->normal->file;
                }
            } else {
                const auto& phong = std::get<PhongAppearance>(material.appearance);
                if (!board) {
                    out.albedo = image(phong.diffuse);
                }
                out.specular = image(phong.specular);
                if (phong.normal) {
                    out.normal = phong.normal->file;
                }
            }
            if (material.surface) {
                const SurfaceTexture& surface = *material.surface;
                out.surface = detail::Surface{surface.pattern == SurfaceTexture::Pattern::Weave ? detail::Surface::Pattern::Weave : detail::Surface::Pattern::Noise,
                                              surface.featureSize, surface.bumpHeight, surface.roughnessVariation};
            }
            if (!out.albedo && !out.roughness && !out.metallic && !out.height && !out.normal && !out.specular && !out.surface) {
                return std::nullopt;
            }
            return out;
        }

        // --- the model --------------------------------------------------------------

        /// What a part of an item's copper is, for the export's choices.
        enum class CopperKind { Pad, Track, Zone };

        /// How far a backdrill's cylinder runs past its named foils, and how much
        /// further past an outer one (docs/STEP Export.md, "Backdrills").
        constexpr double backdrillOvershoot = 0.001;
        constexpr double backdrillClearance = 0.5;

        /// A backdrill or tertiary drill, as docs/STEP Export.md ("Backdrills")
        /// models it: a flat-ended cylinder of the record's size across, on the
        /// placed pad or via, through both named foils and what lies between,
        /// whichever order they are named in.
        struct Backdrill {
            /// A disc on the primary hole's centre, in board coordinates.
            BRep2d cutter;
            /// The stack positions of the named span.
            std::size_t first = 0;
            std::size_t last = 0;
            /// By stack position, the host's copper layers: of the span, where
            /// it also knocks out track and zone copper.
            std::vector<bool> host;
            /// Where along z the cylinder runs.
            double bottom = 0.0;
            double top = 0.0;

            [[nodiscard]] bool spans(std::size_t k) const { return k >= first && k <= last; }

            [[nodiscard]] bool knocksOut(std::size_t k) const { return spans(k) && k < host.size() && host[k]; }
        };

        /// A countersink with an angle, as the DRC measures it (docs/Design Rule
        /// Checking.md): a cone its stored `size` across at its side's outer
        /// copper face, on the hole's centre, narrowing into the board by
        /// `slope` (the tangent of half its angle) for each unit of depth, to
        /// where it stops.  Past its face it runs on as a cylinder, as a
        /// counterbore does, to open what lies on it.
        struct Sink {
            Point2d centre;
            bool front = true;
            double radius = 0.0;
            double slope = 1.0;
            /// The height where it stops: flat there, or at its point.
            double deep = 0.0;
            /// Its pad's footprint's reference (empty for a via's), and what it
            /// is the countersink of: `pad 1 at (x, y)`, `the via at (x, y)`.
            std::string reference;
            std::string of;
        };

        /// A net's name, empty for copper on none.
        std::string netLabel(const std::optional<NetName>& net) {
            return net ? net->name : std::string();
        }

        /// The folder of a net's bodies: `PCB/Nets/<net>`, or `PCB` for none.
        std::vector<std::string> netFolder(const std::string& net) {
            return net.empty() ? std::vector<std::string>{"PCB"} : std::vector<std::string>{"PCB", "Nets", net};
        }

        /// The folder of a component's bodies: `PCB/Components/<reference>`.
        std::vector<std::string> componentFolder(const std::string& reference) {
            return {"PCB", "Components", reference.empty() ? std::string("unreferenced component") : reference};
        }

        /// What a graphic is called: `Line`, `Arc`, `Text - "C1"`...
        template <typename T>
        std::string graphicLabel(const T& value) {
            if constexpr (std::is_same_v<T, board::ShapeItem>) {
                return std::visit(
                    [](const auto& shape) -> std::string {
                        using S = std::decay_t<decltype(shape)>;
                        if constexpr (std::is_same_v<S, geo::Line2d>) {
                            return "Line";
                        } else if constexpr (std::is_same_v<S, geo::Box2d> || std::is_same_v<S, geo::RoundBox2d>) {
                            return "Rectangle";
                        } else if constexpr (std::is_same_v<S, geo::Circle2d>) {
                            return "Circle";
                        } else if constexpr (std::is_same_v<S, geo::Arc2d>) {
                            return "Arc";
                        } else if constexpr (std::is_same_v<S, BRep2d>) {
                            return "Polygon";
                        } else if constexpr (std::is_same_v<S, geo::Bezier2d>) {
                            return "Curve";
                        } else if constexpr (std::is_same_v<S, geo::Ellipse2d>) {
                            return "Ellipse";
                        } else {
                            return "Elliptical Arc";
                        }
                    },
                    value.shape);
            } else if constexpr (std::is_same_v<T, board::FootprintText> || std::is_same_v<T, board::FootprintProperty>) {
                return std::format("Text - \"{}\"", value.attributes.text.text);
            } else if constexpr (std::is_same_v<T, board::TextItem>) {
                return std::format("Text - \"{}\"", value.text.text);
            } else if constexpr (std::is_same_v<T, board::TextBoxItem>) {
                return std::format("Text Box - \"{}\"", value.text.text);
            } else if constexpr (std::is_same_v<T, board::PadItem>) {
                return "Pad";
            } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                return "Dimension";
            } else if constexpr (std::is_same_v<T, board::TableItem>) {
                return "Table";
            } else if constexpr (std::is_same_v<T, board::BarcodeItem>) {
                return "Barcode";
            } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                return "Zone";
            } else {
                return "Graphic";
            }
        }

        /// The value of the footprint field `name`, as stored.
        std::string fieldOf(const board::FootprintInstanceItem& footprint, std::string_view name) {
            for (const auto& child : footprint.footprint.items) {
                if (const auto* field = qicad::getIf<board::FootprintProperty>(&child); field && field->name == name) {
                    return field->attributes.text.text;
                }
            }
            return {};
        }

        /// A pad's land on an outer copper layer, its number and its
        /// footprint's reference.
        struct Land {
            BRep2d shape;
            std::string number;
            std::string reference;

            /// `Pin <number>`.
            [[nodiscard]] std::string pin() const { return number.empty() ? std::string("Pin") : std::format("Pin {}", number); }
        };

        /// Whether boxes `p` and `q` overlap.
        bool boxesMeet(const geo::Box2d& p, const geo::Box2d& q) {
            return p.min().x() <= q.max().x() && q.min().x() <= p.max().x() && p.min().y() <= q.max().y() && q.min().y() <= p.max().y();
        }

        /// Whether `a` and `b`'s bounding boxes overlap.
        bool boxesMeet(const BRep2d& a, const BRep2d& b) { return boxesMeet(a.boundingBox(), b.boundingBox()); }

        /// How far a hole's outline may stray from a bore's and still be the
        /// bore's own hole (mm): this library's convention, about the error
        /// the boolean operations leave.
        constexpr double boreTolerance = 1e-6;

        /// Points along a bore's outline no further apart along it than
        /// `spacing`, edge by edge; none where an edge is not a line or an arc.
        std::optional<std::vector<Point2d>> boreSamples(const BRep2d& bore, double spacing) {
            std::vector<Point2d> out;
            for (const auto& loop : bore.loops) {
                for (const BRep2d::Edge& edge : loop.edges) {
                    double length = 0.0;
                    if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                        length = line->length();
                    } else if (const auto* arc = std::get_if<geo::Arc<double>>(&edge)) {
                        length = arc->length();
                    } else {
                        return std::nullopt;
                    }
                    const auto steps = static_cast<std::size_t>(std::max(4.0, std::ceil(length / spacing)));
                    for (std::size_t k = 0; k < steps; ++k) {
                        out.push_back(BRep2d::pointAlong(edge, static_cast<double>(k) / static_cast<double>(steps)));
                    }
                }
            }
            return out;
        }

        /// `copper` with each of `bores` filled, as uniting them one at a time
        /// gives it, but sparing a union over the whole layer for each bore:
        /// - where a hole of the copper runs along a bore's outline all the way
        ///   round, holding as much as it (as where a via's land was drilled),
        ///   that hole is closed, its loop dropped;
        /// - a bore lying wholly in the copper (as where a zone covers a via),
        ///   its outline clear of every edge and no loop of the copper within
        ///   it, changes nothing;
        /// - the rest are united with it, one at a time.
        BRep2d withBoresFilled(BRep2d copper, const std::vector<const BRep2d*>& bores) {
            if (copper.loops.empty() || bores.empty()) {
                for (const BRep2d* bore : bores) {
                    copper = copper.united(*bore);
                }
                return copper;
            }
            std::vector<geo::Box2d> boxes;
            boxes.reserve(copper.loops.size());
            for (const auto& loop : copper.loops) {
                boxes.push_back(loop.boundingBox());
            }
            // Each bore's outline sampled finely enough that an edge of the
            // copper crossing it between two samples comes within half their
            // spacing of one of them; and how each sample lies, all at once.
            struct Sampled {
                std::size_t first = 0;
                std::size_t count = 0;
                double clearance = 0.0;
            };
            std::vector<std::optional<Sampled>> sampled(bores.size());
            std::vector<Point2d> points;
            std::vector<double> clearances;
            for (std::size_t b = 0; b < bores.size(); ++b) {
                const BRep2d& bore = *bores[b];
                if (bore.loops.size() != 1 || !(std::abs(bore.signedArea()) > 0.0)) {
                    continue;
                }
                const geo::Box2d box = bore.boundingBox();
                const double spacing = 2.0 * (box.size().x() + box.size().y()) / 64.0;
                if (auto samples = boreSamples(bore, spacing)) {
                    sampled[b] = Sampled{points.size(), samples->size(), spacing / 2.0 + boreTolerance};
                    points.insert(points.end(), samples->begin(), samples->end());
                }
            }
            const std::vector<int> windings = copper.windingsAt(points);
            // Clear of every edge by its bore's clearance: the points of the
            // bores of each clearance (each size of bore) measured together.
            std::map<double, std::vector<std::size_t>> byClearance;
            for (const auto& s : sampled) {
                if (s) {
                    for (std::size_t i = s->first; i < s->first + s->count; ++i) {
                        byClearance[s->clearance].push_back(i);
                    }
                }
            }
            std::vector<bool> clear(points.size(), false);
            for (const auto& [clearance, indices] : byClearance) {
                std::vector<Point2d> these;
                these.reserve(indices.size());
                for (const std::size_t i : indices) {
                    these.push_back(points[i]);
                }
                const std::vector<bool> beyond = copper.beyond(these, clearance);
                for (std::size_t j = 0; j < indices.size(); ++j) {
                    clear[indices[j]] = beyond[j];
                }
            }

            std::vector<bool> dropped(copper.loops.size(), false);
            std::vector<const BRep2d*> rest;
            for (std::size_t b = 0; b < bores.size(); ++b) {
                const BRep2d& bore = *bores[b];
                if (!sampled[b]) {
                    rest.push_back(&bore);
                    continue;
                }
                const geo::Box2d box = bore.boundingBox();
                const auto within = [&](const geo::Box2d& inner) {
                    return inner.min().x() >= box.min().x() - boreTolerance && inner.min().y() >= box.min().y() - boreTolerance &&
                           inner.max().x() <= box.max().x() + boreTolerance && inner.max().y() <= box.max().y() + boreTolerance;
                };
                // A hole of the copper along its outline.
                const double area = std::abs(bore.signedArea());
                const double perimeter = 2.0 * (box.size().x() + box.size().y());
                bool closed = false;
                for (std::size_t l = 0; l < copper.loops.size() && !closed; ++l) {
                    const auto& loop = copper.loops[l];
                    if (dropped[l] || !within(boxes[l])) {
                        continue;
                    }
                    const double held = loop.signedArea();
                    if (held >= 0.0 || std::abs(-held - area) > boreTolerance * perimeter) {
                        continue;
                    }
                    const auto along = boreSamples(BRep2d{{loop}}, sampled[b]->clearance);
                    if (along && std::ranges::all_of(*along, [&](const Point2d& p) { return bore.distanceTo(p) <= boreTolerance; })) {
                        dropped[l] = true;
                        closed = true;
                    }
                }
                if (closed) {
                    continue;
                }
                // Wholly in the copper.
                bool inside = true;
                for (std::size_t i = sampled[b]->first; i < sampled[b]->first + sampled[b]->count && inside; ++i) {
                    inside = windings[i] != 0 && clear[i];
                }
                for (std::size_t l = 0; l < copper.loops.size() && inside; ++l) {
                    inside = !within(boxes[l]);
                }
                if (!inside) {
                    rest.push_back(&bore);
                }
            }
            if (std::ranges::find(dropped, true) != dropped.end()) {
                std::vector<BRep2d::Loop> kept;
                for (std::size_t l = 0; l < copper.loops.size(); ++l) {
                    if (!dropped[l]) {
                        kept.push_back(std::move(copper.loops[l]));
                    }
                }
                copper.loops = std::move(kept);
            }
            for (const BRep2d* bore : rest) {
                copper = copper.united(*bore);
            }
            return copper;
        }

        /// A drilled hole.
        struct Hole {
            BRep2d shape;
            bool plated = true;
            bool via = false;
            /// The stack positions it spans, front first.
            std::size_t first = 0;
            std::size_t last = 0;
            std::optional<NetName> net;
            /// A via in a pad: a plated through-hole pad of a footprint not
            /// marked through-hole, numbered as one of its surface-mount pads
            /// is (as thermal vias in an exposed pad are).  Filled as a via
            /// is by `fillAllVias` or the board's `filling`, its pad having
            /// no say of its own.
            bool inPad = false;
            /// A via's, or a via in a pad's: filled; a via's: open (neither
            /// filled, capped nor tented) on each side.
            bool filled = false;
            bool openFront = false;
            bool openBack = false;
            /// A via's: capped at its first (front) and last stack position, where
            /// another via is stacked on it (Builder::capStacks()).
            bool cappedFirst = false;
            bool cappedLast = false;
            /// Its backdrill and tertiary drill, and counterbores.
            std::vector<Backdrill> backdrills;
            /// Its countersinks.
            std::vector<Sink> sinks;
            /// A plated through-hole pad's that gets solder
            /// (StepOptions::solderThroughHole): whether its component stands on
            /// the front (the solder going on the back) or the back; its
            /// footprint's reference and its number.
            std::optional<bool> componentFront;
            std::string reference;
            std::string number;

            /// Whether it is capped at stack position `k`.
            [[nodiscard]] bool cappedAt(std::size_t k) const { return (k == first && cappedFirst) || (k == last && cappedLast); }
        };

        /// Builds the model of a board: its parts, and where they are.
        class Builder {
        public:
            Builder(const Board& board, const Environment& environment, const board::StepOptions& options, std::vector<board::StepWarning>* warnings)
                : _board(board), _environment(environment), _options(options), _warnings(warnings), _stack(detail::copperStack(board)),
                  _heights(heightsOf(board, _stack)) {
                Point2d origin = options.userOrigin;
                if (const auto& setup = board.setup(); setup && options.origin == board::StepOptions::Origin::Auxiliary) {
                    origin = setup->auxiliaryAxisOrigin.value_or(Point2d(0.0, 0.0));
                } else if (setup && options.origin == board::StepOptions::Origin::Grid) {
                    origin = setup->gridOrigin.value_or(Point2d(0.0, 0.0));
                } else if (options.origin != board::StepOptions::Origin::User) {
                    origin = Point2d(0.0, 0.0);
                }
                // (x, y) to (x - ox, oy - y).
                _transform = geo::translationMatrix(Vector2d(-origin.x(), origin.y())) * geo::scaleMatrix(Vector2d(1.0, -1.0));
            }

            Result<detail::step::Model> build() {
                if (_stack.empty()) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, "the board has no copper layers"});
                }
                const BoardMaterials& materials = _environment.stylesheet->materials;
                if (!boardAsked()) {
                    // Only the components: none of the board's copper, holes or
                    // outline is needed, so none is read.
                    if (auto checked = checkThicknesses(materials); !checked) {
                        return std::unexpected(checked.error());
                    }
                    detail::step::Model model;
                    model.components = detail::stepComponents(_board, _environment, _options, stepFrame(), _warnings);
                    return model;
                }
                if (auto read = readCopper(); !read) {
                    return std::unexpected(read.error());
                }
                readHoles();
                _outline = outline();
                _final.resize(_stack.size());
                _finalPads.resize(_stack.size());
                // Each layer on its own: each writes only its own final copper.
                detail::threadPool().forEach(_stack.size(), [&](std::size_t k) {
                    if (!_exported[k].loops.empty()) {
                        const BRep2d cuts = copperCuts(k);
                        _final[k] = _exported[k].subtracted(cuts).intersected(_outline);
                        if (!_exportedPads[k].loops.empty()) {
                            _finalPads[k] = _exportedPads[k].subtracted(cuts).intersected(_outline);
                        }
                        cutPads(k);
                    }
                });
                if (auto checked = checkThicknesses(materials); !checked) {
                    return std::unexpected(checked.error());
                }

                detail::step::Model model;
                if (_options.boardBody) {
                    if (auto added = dielectrics(model); !added) {
                        return std::unexpected(added.error());
                    }
                }
                if (auto added = copper(model); !added) {
                    return std::unexpected(added.error());
                }
                for (const bool front : {true, false}) {
                    if (auto added = surfaces(model, front); !added) {
                        return std::unexpected(added.error());
                    }
                }
                model.countersinks = countersinks();
                model.components = detail::stepComponents(_board, _environment, _options, stepFrame(), _warnings);
                return model;
            }

            /// Where the scene's planes lie, and its origin in board coordinates.
            board::SceneFrame sceneFrame() const {
                board::SceneFrame out;
                const auto inverse = _transform.inverse();
                out.origin = inverse ? geo::transformPoint(*inverse, Point2d(0.0, 0.0)) : Point2d(0.0, 0.0);
                if (!_heights.foils.empty()) {
                    out.frontCopperOuterZ = _heights.foils.front().second;
                    out.backCopperOuterZ = _heights.foils.back().first;
                }
                out.frontMountZ = out.frontCopperOuterZ + detail::modelStandoff;
                out.backMountZ = out.backCopperOuterZ - detail::modelStandoff;
                out.boardThickness = out.frontCopperOuterZ - out.backCopperOuterZ;
                return out;
            }

            /// Have build() gather the solder paste into `deposits`, to melt
            /// (detail::reflow::melt()), telling of paste it cannot melt.
            void gatherDeposits(std::vector<detail::reflow::Deposit>* deposits) { _deposits = deposits; }

            /// What to say of the countersink at `k` in the countersinks of the
            /// model build() made, left uncut in some solid.
            board::StepWarning uncut(std::size_t k) const {
                for (const Hole& hole : _holes) {
                    for (const Sink& sink : hole.sinks) {
                        if (k-- == 0) {
                            return {sink.reference, sink.centre, {},
                                    std::format("the {} countersink of {} is left uncut in a solid this library cannot cut it from", sink.front ? "front" : "back", sink.of)};
                        }
                    }
                }
                return {};
            }

        private:
            /// Whether anything of the board itself is asked for: its body,
            /// copper, silkscreen, mask, finish or solder.  Without them the
            /// model is only the components, and their countersinks (which cut
            /// only the board's own parts) are not needed.
            bool boardAsked() const {
                return _options.boardBody || _options.tracks || _options.pads || _options.zones || _options.silkscreen || _options.solderMask ||
                       _options.copperFinish || _options.solder || _options.solderThroughHole;
            }

            /// Where the components stand.
            detail::StepFrame stepFrame() const { return {_transform, _heights.foils.front().second, _heights.foils.back().first}; }

            /// That every thickness `materials` give is positive.
            static Result<void> checkThicknesses(const BoardMaterials& materials) {
                for (const auto* material : {&materials.maskFront, &materials.maskBack, &materials.copperSurface, &materials.solder, &materials.silkscreen}) {
                    if (material->thickness && !(*material->thickness > 0.0)) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, "a material's thickness is not positive"});
                    }
                }
                return {};
            }

            // --- reading the board ---------------------------------------------------

            /// Each copper layer's copper, all of it and what is exported.
            Result<void> readCopper() {
                _all.resize(_stack.size());
                _allPads.resize(_stack.size());
                _exported.resize(_stack.size());
                _exportedPads.resize(_stack.size());
                _exportedNets.resize(_stack.size());
                _allNets.resize(_stack.size());
                _lands.resize(_stack.size());
                // The layers side by side, each writing only its own.
                std::vector<std::optional<Error>> failed(_stack.size());
                detail::threadPool().forEach(_stack.size(), [&](std::size_t k) {
                    const bool outer = k == 0 || k + 1 == _stack.size();
                    const bool eligible = outer || _options.innerCopper;
                    if (!eligible) {
                        return;
                    }
                    std::vector<BRep2d> all;
                    std::vector<BRep2d> allPads;
                    std::vector<BRep2d> exported;
                    std::vector<BRep2d> exportedPads;
                    std::map<std::string, std::vector<BRep2d>> allNets;
                    for (const board::Item& item : _board.items()) {
                        auto parts = _board.copperShapes(item, _stack[k], _environment);
                        if (!parts) {
                            failed[k] = parts.error();
                            return;
                        }
                        for (auto& part : *parts) {
                            const CopperKind kind = kindOf(item, part.child);
                            const bool selected = (kind == CopperKind::Pad ? _options.pads : kind == CopperKind::Zone ? _options.zones : _options.tracks) &&
                                                  netSelected(part.net);
                            if (selected) {
                                _exportedNets[k][netLabel(part.net)].push_back(part.shape);
                                exported.push_back(part.shape);
                                if (kind == CopperKind::Pad) {
                                    exportedPads.push_back(part.shape);
                                }
                            }
                            if (outer) {
                                if (kind == CopperKind::Pad) {
                                    allPads.push_back(part.shape);
                                    _lands[k].push_back(landOf(item, part.child, part.shape));
                                }
                                allNets[netLabel(part.net)].push_back(part.shape);
                                all.push_back(std::move(part.shape));
                            }
                        }
                    }
                    // Its unions side by side: all of it, its pads, what is
                    // exported and its pads, and each net's.
                    std::vector<std::pair<const std::vector<BRep2d>*, BRep2d*>> unions = {
                        {&all, &_all[k]}, {&allPads, &_allPads[k]}, {&exported, &_exported[k]}, {&exportedPads, &_exportedPads[k]}};
                    for (auto& [net, shapes] : allNets) {
                        unions.emplace_back(&shapes, &_allNets[k][net]);
                    }
                    detail::threadPool().forEach(unions.size(), [&](std::size_t i) { *unions[i].second = BRep2d::united(*unions[i].first); });
                });
                for (const std::optional<Error>& failure : failed) {
                    if (failure) {
                        return std::unexpected(*failure);
                    }
                }
                return {};
            }

            /// Which of `footprint`'s plated through-hole pads, by number, a pin
            /// is soldered into (StepOptions::solderThroughHole): all of a
            /// through-hole footprint's; a surface-mount footprint's (a
            /// connector's, say, whose pins pass through the board though its
            /// library calls it surface-mount) save those sharing a number with
            /// one of its surface-mount pads, which are vias in that pad, as
            /// thermal vias are in an exposed pad; and no other footprint's (a
            /// mounting hole's, say).
            static std::function<bool(const std::string&)> solderedPadNumbers(const board::FootprintInstanceItem& footprint) {
                const auto& attributes = footprint.footprint.attributes;
                if (std::ranges::find(attributes, "through_hole") != attributes.end()) {
                    return [](const std::string&) { return true; };
                }
                if (std::ranges::find(attributes, "smd") == attributes.end()) {
                    return [](const std::string&) { return false; };
                }
                std::set<std::string> surface;
                for (const board::FootprintItem& child : footprint.footprint.items) {
                    if (const auto* pad = qicad::getIf<board::PadItem>(&child); pad && pad->type == board::PadType::Smd) {
                        surface.insert(pad->number);
                    }
                }
                return [surface = std::move(surface)](const std::string& number) { return !surface.contains(number); };
            }

            /// Which of a footprint's plated through-hole pads are vias in its
            /// pads (Hole::inPad): by number, those sharing it with a
            /// surface-mount pad, in a footprint not marked through-hole.
            static std::function<bool(const std::string&)> viaPadNumbers(const board::FootprintInstanceItem& footprint) {
                const auto& attributes = footprint.footprint.attributes;
                if (std::ranges::find(attributes, "through_hole") != attributes.end()) {
                    return [](const std::string&) { return false; };
                }
                std::set<std::string> surface;
                for (const board::FootprintItem& child : footprint.footprint.items) {
                    if (const auto* pad = qicad::getIf<board::PadItem>(&child); pad && pad->type == board::PadType::Smd) {
                        surface.insert(pad->number);
                    }
                }
                return [surface = std::move(surface)](const std::string& number) { return surface.contains(number); };
            }

            /// A footprint's pad's land, with its number and reference.
            static Land landOf(const board::Item& item, std::optional<std::size_t> child, const BRep2d& shape) {
                Land out{shape, {}, {}};
                if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                    out.reference = fieldOf(*footprint, "Reference");
                    if (child && *child < footprint->footprint.items.size()) {
                        if (const auto* pad = qicad::getIf<board::PadItem>(&footprint->footprint.items[*child])) {
                            out.number = pad->number;
                        }
                    }
                }
                return out;
            }

            /// What the graphic `item` (or its footprint's `child`) is called.
            static std::string labelOf(const board::Item& item, std::optional<std::size_t> child) {
                std::string out = "Graphic";
                const auto name = [&](const auto& value) { out = graphicLabel(value); };
                if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                    if (child && *child < footprint->footprint.items.size()) {
                        qicad::visit(name, footprint->footprint.items[*child]);
                    }
                } else {
                    qicad::visit(name, item);
                }
                return out;
            }

            CopperKind kindOf(const board::Item& item, std::optional<std::size_t> child) const {
                CopperKind kind = CopperKind::Track;
                const auto classify = [&](const auto& value) {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, board::PadItem>) {
                        kind = CopperKind::Pad;
                    } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                        kind = CopperKind::Zone;
                    }
                };
                if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item); footprint && child) {
                    if (*child < footprint->footprint.items.size()) {
                        qicad::visit(classify, footprint->footprint.items[*child]);
                    }
                } else {
                    qicad::visit(classify, item);
                }
                return kind;
            }

            bool netSelected(const std::optional<NetName>& net) const {
                if (_options.netFilter.empty()) {
                    return true;
                }
                return net && std::ranges::any_of(_options.netFilter, [&](const std::string& pattern) { return detail::wildcard(pattern, net->name); });
            }

            std::size_t positionOf(const std::string& layer, std::size_t otherwise) const {
                const auto found = std::ranges::find(_stack, layer);
                return found == _stack.end() ? otherwise : static_cast<std::size_t>(found - _stack.begin());
            }

            void readHoles() {
                const auto& setup = _board.setup();
                for (const board::Item& item : _board.items()) {
                    if (const auto* via = qicad::getIf<board::ViaItem>(&item)) {
                        const board::ViaLayers span = via->layers.value_or(board::ViaLayers{"F.Cu", "B.Cu"});
                        std::size_t first = positionOf(span.start, 0);
                        std::size_t last = positionOf(span.end, _stack.size() - 1);
                        if (first > last) {
                            std::swap(first, last);
                        }
                        std::vector<BRep2d> shapes;
                        for (auto& [child, shape] : detail::drilledHoles(item, _stack[first], _stack)) {
                            shapes.push_back(std::move(shape));
                        }
                        Hole hole;
                        hole.shape = BRep2d::united(shapes);
                        if (hole.shape.loops.empty()) {
                            continue;
                        }
                        hole.via = true;
                        hole.first = first;
                        hole.last = last;
                        hole.net = via->net;
                        const board::ResolvedViaProtection protection = _board.protection(*via);
                        hole.filled = _options.fillAllVias || protection.filled;
                        hole.openFront = !hole.filled && !protection.capped && !protection.tentedFront;
                        hole.openBack = !hole.filled && !protection.capped && !protection.tentedBack;
                        hole.backdrills = backdrillsOf(via->backdrill, via->tertiaryDrill, hole.shape, layersBetween(first, last));
                        addPostMachining(hole, via->frontPostMachining, via->backPostMachining, {},
                                         std::format("the via at ({}, {})", via->position().position.x(), via->position().position.y()));
                        _holes.push_back(std::move(hole));
                        continue;
                    }
                    const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                    if (!footprint) {
                        continue;
                    }
                    const auto soldered = solderedPadNumbers(*footprint);
                    const auto viaPad = viaPadNumbers(*footprint);
                    for (auto& [child, shape] : detail::drilledHoles(item, _stack.front(), _stack)) {
                        if (!child || *child >= footprint->footprint.items.size() || shape.loops.empty()) {
                            continue;
                        }
                        const auto* pad = qicad::getIf<board::PadItem>(&footprint->footprint.items[*child]);
                        Hole hole;
                        hole.shape = std::move(shape);
                        hole.plated = !pad || pad->type != board::PadType::NonPlatedThroughHole;
                        hole.first = 0;
                        hole.last = _stack.size() - 1;
                        hole.net = pad ? pad->net : std::nullopt;
                        if (pad && pad->type == board::PadType::ThroughHole && viaPad(pad->number)) {
                            hole.inPad = true;
                            hole.filled = _options.fillAllVias || (setup && setup->filling.value_or(false));
                        }
                        // Solder on the other side from the component.
                        if (pad && _options.solderThroughHole && pad->type == board::PadType::ThroughHole && soldered(pad->number) &&
                            detail::footprintSelected(*footprint, _options)) {
                            hole.componentFront = footprint->layer() != "B.Cu";
                            hole.reference = fieldOf(*footprint, "Reference");
                            hole.number = pad->number;
                        }
                        if (pad) {
                            hole.backdrills = backdrillsOf(pad->backdrill, pad->tertiaryDrill, hole.shape, padLayers(*pad));
                            const geo::Box2d box = hole.shape.boundingBox();
                            const Point2d at((box.min().x() + box.max().x()) / 2.0, (box.min().y() + box.max().y()) / 2.0);
                            addPostMachining(hole, pad->frontPostMachining, pad->backPostMachining, fieldOf(*footprint, "Reference"),
                                             std::format("pad {} at ({}, {})", pad->number, at.x(), at.y()));
                        }
                        _holes.push_back(std::move(hole));
                    }
                }
                capStacks();
            }

            /// Where vias are stacked, this library's convention, as a stack is built
            /// (the lower via filled and plated over, the upper one drilled down onto
            /// it), where docs/STEP Export.md cuts every hole out of all the copper it
            /// spans: at an inner copper layer where a plated via ends from above and
            /// another of its net ends from below, their drilled holes overlapping,
            /// the land is solid, a cap that each via's barrel and fill meet from its
            /// own side.  Otherwise a via drilled narrower than the one it stands on
            /// would end inside the other's hole, touching nothing there.
            void capStacks() {
                const std::size_t n = _stack.size();
                // By stack position, the vias ending there from above and from below,
                // and each one's drilled hole.
                std::vector<std::vector<std::size_t>> fromAbove(n);
                std::vector<std::vector<std::size_t>> fromBelow(n);
                std::map<std::size_t, BRep2d> drills;
                for (std::size_t i = 0; i < _holes.size(); ++i) {
                    const Hole& hole = _holes[i];
                    if (!hole.via || !hole.plated || hole.first >= hole.last) {
                        continue;
                    }
                    if (hole.last + 1 < n) {
                        fromAbove[hole.last].push_back(i);
                        drills.try_emplace(i, drilled(hole));
                    }
                    if (hole.first > 0) {
                        fromBelow[hole.first].push_back(i);
                        drills.try_emplace(i, drilled(hole));
                    }
                }
                for (std::size_t k = 1; k + 1 < n; ++k) {
                    for (const std::size_t a : fromAbove[k]) {
                        for (const std::size_t b : fromBelow[k]) {
                            Hole& upper = _holes[a];
                            Hole& lower = _holes[b];
                            if (netLabel(upper.net) == netLabel(lower.net) && boxesMeet(drills.at(a), drills.at(b)) &&
                                !drills.at(a).intersected(drills.at(b)).loops.empty()) {
                                upper.cappedLast = true;
                                lower.cappedFirst = true;
                            }
                        }
                    }
                }
                // A filled via, or via in a pad, is plated over where it reaches
                // the outer copper, as fabricators cap filled vias: its barrel and
                // fill stop under the foil, and the foil, and the finish and paste
                // on it, run on over it.  Not where a backdrill opens that side.
                for (Hole& hole : _holes) {
                    if (!(hole.via || hole.inPad) || !hole.plated || !hole.filled) {
                        continue;
                    }
                    const auto opened = [&](std::size_t k) {
                        return std::ranges::any_of(hole.backdrills, [&](const Backdrill& b) { return b.spans(k); }) ||
                               std::ranges::any_of(hole.sinks, [&](const Sink& sink) { return sink.front == (k == 0); });
                    };
                    if (hole.first == 0 && !opened(0)) {
                        hole.cappedFirst = true;
                    }
                    if (hole.last + 1 == n && !opened(n - 1)) {
                        hole.cappedLast = true;
                    }
                }
                // The caps' copper: the vias' lands there are drilled (copperShapes()),
                // so each capped via's bore is copper of its net's there too.
                // All the outer copper, as the finish and paste see it, capped too.
                // Gathered, each layer's and each net's there, and filled at once.
                std::vector<std::vector<const BRep2d*>> boresOn(n);
                std::vector<std::map<std::string, std::vector<const BRep2d*>>> netBoresOn(n);
                for (const Hole& hole : _holes) {
                    for (const std::size_t k : {hole.first, hole.last}) {
                        if (hole.cappedAt(k) && (k == 0 || k + 1 == n) && !_all[k].loops.empty()) {
                            boresOn[k].push_back(&hole.shape);
                            netBoresOn[k][netLabel(hole.net)].push_back(&hole.shape);
                        }
                    }
                }
                // Each layer's and each net's filled side by side.
                std::vector<std::pair<BRep2d*, const std::vector<const BRep2d*>*>> filling;
                for (std::size_t k = 0; k < n; ++k) {
                    if (!boresOn[k].empty()) {
                        filling.emplace_back(&_all[k], &boresOn[k]);
                    }
                    for (const auto& [net, bores] : netBoresOn[k]) {
                        filling.emplace_back(&_allNets[k][net], &bores);
                    }
                }
                detail::threadPool().forEach(filling.size(), [&](std::size_t i) {
                    BRep2d& copper = *filling[i].first;
                    copper = withBoresFilled(std::move(copper), *filling[i].second);
                });
                std::vector<std::vector<BRep2d>> caps(n);
                for (const Hole& hole : _holes) {
                    if (!_options.tracks || !netSelected(hole.net)) {
                        continue;
                    }
                    for (const std::size_t k : {hole.first, hole.last}) {
                        const auto net = _exportedNets[k].find(netLabel(hole.net));
                        if (hole.cappedAt(k) && net != _exportedNets[k].end()) {
                            net->second.push_back(hole.shape);
                            caps[k].push_back(hole.shape);
                        }
                    }
                }
                detail::threadPool().forEach(n, [&](std::size_t k) {
                    if (!caps[k].empty()) {
                        caps[k].push_back(std::move(_exported[k]));
                        _exported[k] = BRep2d::united(caps[k]);
                    }
                });
            }

            /// The board's region, or the documented fallbacks.
            BRep2d outline() const {
                BRep2d region = detail::boardRegion(_board);
                if (!region.loops.empty()) {
                    return region;
                }
                std::optional<geo::Box2d> box;
                const auto include = [&](const geo::Box2d& more) {
                    if (!box) {
                        box = geo::Box2d{more.min(), more.max()};
                        return;
                    }
                    box = geo::Box2d{Point2d(std::min(box->start.x(), more.min().x()), std::min(box->start.y(), more.min().y())),
                                     Point2d(std::max(box->end.x(), more.max().x()), std::max(box->end.y(), more.max().y()))};
                };
                for (const auto& cut : detail::edgeCuts(_board)) {
                    if (!cut.edges.loops.empty()) {
                        include(cut.edges.boundingBox());
                    }
                }
                if (!box || box->size().x() <= 0.0 || box->size().y() <= 0.0) {
                    box.reset();
                    for (const BRep2d& copper : _all) {
                        if (!copper.loops.empty()) {
                            include(copper.boundingBox());
                        }
                    }
                }
                if (!box) {
                    box = geo::Box2d{Point2d(0.0, 0.0), Point2d(0.0, 0.0)};
                }
                if (box->size().x() <= 0.0 || box->size().y() <= 0.0) {
                    box = geo::Box2d{box->start - Point2d(1.0, 1.0), box->end + Point2d(1.0, 1.0)};
                }
                const Point2d corners[] = {box->start, Point2d(box->end.x(), box->start.y()), box->end, Point2d(box->start.x(), box->end.y())};
                BRep2d::Loop loop;
                for (std::size_t i = 0; i < 4; ++i) {
                    loop.edges.emplace_back(geo::Line2d{corners[i], corners[(i + 1) % 4]});
                }
                return BRep2d{{std::move(loop)}};
            }

            // --- holes --------------------------------------------------------------

            /// Whether a hole's barrel (and fill) is modelled.
            bool barrelled(const Hole& hole) const {
                if (!hole.plated) {
                    return false;
                }
                return (hole.via ? _options.tracks && _options.cutViasInBody : _options.pads) && netSelected(hole.net);
            }

            /// What a hole takes out of the board: its drill, widened by the plating when plated.
            BRep2d drilled(const Hole& hole) const { return hole.plated ? hole.shape.expanded(_options.platingThickness) : hole.shape; }

            /// The bottom and top of the copper a hole spans.
            std::pair<double, double> spanOf(const Hole& hole) const {
                double bottom = _heights.foils[hole.first].first;
                double top = _heights.foils[hole.first].second;
                for (std::size_t k = hole.first; k <= hole.last; ++k) {
                    bottom = std::min(bottom, _heights.foils[k].first);
                    top = std::max(top, _heights.foils[k].second);
                }
                return {bottom, top};
            }

            /// The bottom and top of a hole's barrel and fill: the copper it spans, but
            /// for a foil it is capped at (capStacks()), which they meet.
            std::pair<double, double> barrelSpanOf(const Hole& hole) const {
                auto [bottom, top] = spanOf(hole);
                if (hole.cappedFirst) {
                    top = _heights.foils[hole.first].first;
                }
                if (hole.cappedLast) {
                    bottom = _heights.foils[hole.last].second;
                }
                return {bottom, top};
            }

            /// What the holes take out of the copper of stack position `k`: not a
            /// stacked via's cap (capStacks()).
            BRep2d copperCuts(std::size_t k) const {
                std::vector<BRep2d> cuts;
                for (const Hole& hole : _holes) {
                    if (k < hole.first || k > hole.last || hole.cappedAt(k)) {
                        continue;
                    }
                    if (barrelled(hole)) {
                        cuts.push_back(drilled(hole));
                    } else if (!((hole.via || hole.inPad) && _options.fillAllVias)) {
                        cuts.push_back(hole.shape);
                    }
                }
                for (BRep2d& cutter : backdrillCutters(k)) {
                    cuts.push_back(std::move(cutter));
                }
                return BRep2d::united(cuts);
            }

            /// Every hole reaching the outer copper of a side, as it takes out of the board.
            BRep2d holesAt(bool front, bool pads, bool vias) const {
                const std::size_t k = front ? 0 : _stack.size() - 1;
                std::vector<BRep2d> out;
                for (const Hole& hole : _holes) {
                    if (k >= hole.first && k <= hole.last && !hole.cappedAt(k) && (hole.via ? vias : pads)) {
                        out.push_back(drilled(hole));
                    }
                }
                return BRep2d::united(out);
            }

            // --- backdrills ---------------------------------------------------------

            /// What `backdrill` and `tertiary` make of the primary hole `hole`, whose host
            /// has the copper layers `host`.  The cutter is centred on the hole (on the
            /// placed pad or via, which a drill offset does not move), its size as stored:
            /// a footprint's scale does not scale it (docs/STEP Export.md).
            std::vector<Backdrill> backdrillsOf(const std::optional<board::LayerSpanDrill>& backdrill, const std::optional<board::LayerSpanDrill>& tertiary,
                                                const BRep2d& hole, const std::vector<bool>& host) const {
                std::vector<Backdrill> out;
                const geo::Box2d box = hole.boundingBox();
                const Point2d centre((box.min().x() + box.max().x()) / 2.0, (box.min().y() + box.max().y()) / 2.0);
                for (const auto* drill : {&backdrill, &tertiary}) {
                    if (!*drill || !((*drill)->size.value_or(0.0) > 0.0) || !(*drill)->startLayer || !(*drill)->endLayer) {
                        continue;
                    }
                    const std::size_t start = positionOf(*(*drill)->startLayer, _stack.size());
                    const std::size_t end = positionOf(*(*drill)->endLayer, _stack.size());
                    if (start == _stack.size() || end == _stack.size()) {
                        continue;
                    }
                    Backdrill cut;
                    cut.first = std::min(start, end);
                    cut.last = std::max(start, end);
                    cut.host = host;
                    // From the lowest face of the two foils to the highest, a little
                    // past each, and past an outer one to clear what lies on it.
                    const auto& upper = _heights.foils[cut.first];
                    const auto& lower = _heights.foils[cut.last];
                    cut.bottom = std::min(upper.first, lower.first) - backdrillOvershoot - (cut.last + 1 == _stack.size() ? backdrillClearance : 0.0);
                    cut.top = std::max(upper.second, lower.second) + backdrillOvershoot + (cut.first == 0 ? backdrillClearance : 0.0);
                    cut.cutter = geo::Circle2d{centre, *(*drill)->size / 2.0}.brep();
                    out.push_back(std::move(cut));
                }
                return out;
            }

            /// Adds `front` and `back` to `hole`'s cuts.  A counterbore, and a
            /// countersink with no angle (this library's choice), is a flat-bottomed
            /// cylinder from its face of the board `depth` in, on the hole's centre,
            /// its size as stored, as a backdrill's (a footprint's scale does not
            /// scale it).  It takes out all the copper on the layers it reaches, those
            /// nearer its face than its depth as the DRC measures it (docs/Design
            /// Rule Checking.md), and runs past its face as a backdrill does past an
            /// outer foil, to open what lies on it.  One with no depth cuts nothing.
            /// A countersink with an angle is a cone (Sink), cut from the solids once
            /// they are made (Detail/StepCuts.hpp).  One whose angle is a half turn
            /// or more is flat, and cuts nothing (this library's choice).
            void addPostMachining(Hole& hole, const std::optional<board::PostMachining>& front, const std::optional<board::PostMachining>& back,
                                  const std::string& reference, const std::string& of) {
                const std::size_t n = _stack.size();
                if (n == 0) {
                    return;
                }
                const geo::Box2d box = hole.shape.boundingBox();
                const Point2d centre((box.min().x() + box.max().x()) / 2.0, (box.min().y() + box.max().y()) / 2.0);
                for (const bool isFront : {true, false}) {
                    const auto& machining = isFront ? front : back;
                    if (!machining || !(machining->size.value_or(0.0) > 0.0)) {
                        continue;
                    }
                    const double size = *machining->size;
                    const bool countersink = machining->kind == board::PostMachiningKind::Countersink && machining->angle && machining->angle->radians() > 0.0;
                    if (countersink && !(machining->angle->radians() < std::numbers::pi)) {
                        continue;
                    }
                    // A countersink with no depth reaches its point.
                    const double slope = countersink ? std::tan(machining->angle->radians() / 2.0) : 0.0;
                    const double point = countersink ? size / 2.0 / slope : 0.0;
                    const double depth = machining->depth.value_or(point);
                    if (!(depth > 0.0)) {
                        continue;
                    }
                    if (!_depths) {
                        _depths = detail::layerDepths(_board, _stack);
                    }
                    const auto& distances = isFront ? _depths->fromFront : _depths->fromBack;
                    // The layers it reaches, from its own face in.
                    std::size_t reached = 0;
                    for (std::size_t i = 0; i < n; ++i) {
                        const std::size_t l = isFront ? i : n - 1 - i;
                        const double distance = l < distances.size() ? distances[l] : (i == 0 ? 0.0 : depth);
                        if (std::llround(distance * 1e6) >= std::llround(depth * 1e6)) {
                            break;
                        }
                        ++reached;
                    }
                    if (reached == 0) {
                        continue;
                    }
                    const double face = isFront ? _heights.foils.front().second : _heights.foils.back().first;
                    if (!countersink) {
                        Backdrill cut;
                        cut.first = isFront ? 0 : n - reached;
                        cut.last = isFront ? reached - 1 : n - 1;
                        cut.host.assign(n, true);
                        if (isFront) {
                            cut.top = face + backdrillOvershoot + backdrillClearance;
                            cut.bottom = face - depth;
                        } else {
                            cut.bottom = face - backdrillOvershoot - backdrillClearance;
                            cut.top = face + depth;
                        }
                        cut.cutter = geo::Circle2d{centre, size / 2.0}.brep();
                        hole.backdrills.push_back(std::move(cut));
                        continue;
                    }
                    // How deep it goes in the model: no further than its point, but
                    // through all of the foil of the last layer it reaches, and into
                    // none of the next (this library's choice, so that the copper it
                    // takes is the copper the DRC says it opens).
                    const auto inward = [&](double z) { return isFront ? face - z : z - face; };
                    const std::size_t last = isFront ? reached - 1 : n - reached;
                    const auto& [lastBottom, lastTop] = _heights.foils[last];
                    double reach = std::min(depth, point);
                    double deep = isFront ? face - reach : face + reach;
                    const double lastFar = inward(isFront ? lastBottom : lastTop);
                    if (lastFar > reach && reach < point) {
                        reach = std::min(lastFar, point);
                        deep = lastFar <= point ? (isFront ? lastBottom : lastTop) : (isFront ? face - point : face + point);
                    }
                    if (reached < n) {
                        const std::size_t next = isFront ? reached : n - 1 - reached;
                        const auto& [nextBottom, nextTop] = _heights.foils[next];
                        if (inward(isFront ? nextTop : nextBottom) < reach) {
                            deep = isFront ? nextTop : nextBottom;
                        }
                    }
                    hole.sinks.push_back(Sink{centre, isFront, size / 2.0, slope, deep, reference, of});
                }
            }

            /// The discs the countersinks from the front (or back) open their side's
            /// surfaces with.
            std::vector<BRep2d> sinkDiscs(bool front) const {
                std::vector<BRep2d> out;
                for (const Hole& hole : _holes) {
                    for (const Sink& sink : hole.sinks) {
                        if (sink.front == front) {
                            out.push_back(geo::Circle2d{sink.centre, sink.radius}.brep());
                        }
                    }
                }
                return out;
            }

            /// The countersinks from the front (or back), past its face, as
            /// cylinders: what they take from what lies there.
            std::vector<Backdrill> sinkCylinders(bool front) const {
                std::vector<Backdrill> out;
                const double face = front ? _heights.foils.front().second : _heights.foils.back().first;
                for (BRep2d& disc : sinkDiscs(front)) {
                    Backdrill cut;
                    cut.first = cut.last = front ? 0 : _stack.size() - 1;
                    cut.cutter = std::move(disc);
                    cut.bottom = front ? face : face - backdrillOvershoot - backdrillClearance;
                    cut.top = front ? face + backdrillOvershoot + backdrillClearance : face;
                    out.push_back(std::move(cut));
                }
                return out;
            }

            /// The countersinks, as the model cuts them from its solids.
            std::vector<detail::step::Countersink> countersinks() const {
                std::vector<detail::step::Countersink> out;
                for (const Hole& hole : _holes) {
                    for (const Sink& sink : hole.sinks) {
                        const double face = sink.front ? _heights.foils.front().second : _heights.foils.back().first;
                        out.push_back({geo::transformPoint(_transform, sink.centre), face, sink.radius, sink.slope, sink.deep, sink.front});
                    }
                }
                return out;
            }

            /// By stack position, whether `pad`'s `layers` name the copper layer there.
            std::vector<bool> padLayers(const board::PadItem& pad) const {
                std::vector<bool> out(_stack.size(), false);
                for (std::size_t k = 0; k < _stack.size(); ++k) {
                    out[k] = detail::takesLayer(pad.layers, _stack[k]);
                }
                return out;
            }

            /// By stack position, the layers from `first` to `last`.
            std::vector<bool> layersBetween(std::size_t first, std::size_t last) const {
                std::vector<bool> out(_stack.size(), false);
                for (std::size_t k = first; k <= last && k < _stack.size(); ++k) {
                    out[k] = true;
                }
                return out;
            }

            /// The cutters of the backdrills knocking the copper of stack position `k`
            /// out (all of it, whatever its net, the options aside), or with `padsOnly`
            /// those reaching it that cut only the pads' solids there.
            std::vector<BRep2d> backdrillCutters(std::size_t k, bool padsOnly = false) const {
                std::vector<BRep2d> out;
                for (const Hole& hole : _holes) {
                    for (const Backdrill& cut : hole.backdrills) {
                        if (padsOnly ? cut.spans(k) && !cut.knocksOut(k) : cut.knocksOut(k)) {
                            out.push_back(cut.cutter);
                        }
                    }
                }
                return out;
            }

            /// Takes the backdrills that reach stack position `k` but not its track and
            /// zone copper out of the pads' copper there.
            void cutPads(std::size_t k) {
                const std::vector<BRep2d> cutters = backdrillCutters(k, true);
                if (cutters.empty() || _finalPads[k].loops.empty()) {
                    return;
                }
                const BRep2d cut = BRep2d::united(cutters);
                _final[k] = _final[k].subtracted(_finalPads[k].intersected(cut));
                _finalPads[k] = _finalPads[k].subtracted(cut);
            }

            /// `holes` and the backdrills whose span takes in the outer copper at stack
            /// position `k`, and the countersinks from the front (or back) when
            /// `sinksFrom` says which: what is open at that face, whether the host is
            /// tented, capped or filled.
            BRep2d withBackdrills(BRep2d holes, std::size_t k, std::optional<bool> sinksFrom) const {
                std::vector<BRep2d> open;
                for (const Hole& hole : _holes) {
                    for (const Backdrill& cut : hole.backdrills) {
                        if (cut.spans(k)) {
                            open.push_back(cut.cutter);
                        }
                    }
                }
                if (sinksFrom) {
                    for (BRep2d& disc : sinkDiscs(*sinksFrom)) {
                        open.push_back(std::move(disc));
                    }
                }
                if (open.empty()) {
                    return holes;
                }
                open.push_back(std::move(holes));
                return BRep2d::united(open);
            }

            /// Every backdrill, whatever the options, but for one in a hole through every
            /// dielectric already that takes nothing more of the body than the hole does.
            std::vector<const Backdrill*> allBackdrills(bool body) const {
                std::vector<const Backdrill*> out;
                for (const Hole& hole : _holes) {
                    const bool through = !hole.via || (_options.cutViasInBody && hole.first == 0 && hole.last + 1 == _stack.size());
                    for (const Backdrill& cut : hole.backdrills) {
                        if (!(body && through && cut.cutter.subtracted(drilled(hole)).loops.empty())) {
                            out.push_back(&cut);
                        }
                    }
                }
                return out;
            }

            /// `levels` in order, those within a nanometre of each other made one.
            static void ordered(std::vector<double>& levels) {
                std::ranges::sort(levels);
                levels.erase(std::unique(levels.begin(), levels.end(), [](double a, double b) { return std::abs(a - b) < 1e-9; }), levels.end());
            }

            /// `levels` and the heights within (`bottom`, `top`) where `cuts` stop.
            static void addStops(std::vector<double>& levels, const std::vector<const Backdrill*>& cuts, double bottom, double top) {
                for (const Backdrill* cut : cuts) {
                    for (const double level : {cut->bottom, cut->top}) {
                        if (level > bottom + 1e-9 && level < top - 1e-9) {
                            levels.push_back(level);
                        }
                    }
                }
            }

            /// The cutters of `cuts` cutting at height `z`.
            static std::vector<BRep2d> cuttersAt(const std::vector<const Backdrill*>& cuts, double z) {
                std::vector<BRep2d> out;
                for (const Backdrill* cut : cuts) {
                    if (z > cut->bottom && z < cut->top) {
                        out.push_back(cut->cutter);
                    }
                }
                return out;
            }

            /// `region` extruded from `bottom` to `top` as extrude() does, less each of
            /// `cuts` over the heights it cuts: split where those reaching it stop.
            void extrudeCut(const BRep2d& region, double bottom, double top, const std::vector<const Backdrill*>& cuts, std::vector<Prism>& out) const {
                std::vector<const Backdrill*> reaching;
                const geo::Box2d box = region.boundingBox();
                for (const Backdrill* cut : cuts) {
                    const geo::Box2d reach = cut->cutter.boundingBox();
                    const bool near = reach.min().x() <= box.max().x() && reach.max().x() >= box.min().x() && reach.min().y() <= box.max().y() && reach.max().y() >= box.min().y();
                    if (near && cut->bottom < top && cut->top > bottom && !region.intersected(cut->cutter).loops.empty()) {
                        reaching.push_back(cut);
                    }
                }
                std::vector<double> levels = {bottom, top};
                addStops(levels, reaching, bottom, top);
                ordered(levels);
                for (std::size_t i = 0; i + 1 < levels.size(); ++i) {
                    const std::vector<BRep2d> cutters = cuttersAt(reaching, (levels[i] + levels[i + 1]) / 2.0);
                    extrude(cutters.empty() ? region : region.subtracted(cutters), levels[i], levels[i + 1], out);
                }
            }

            // --- parts --------------------------------------------------------------

            /// `region` in the model's frame, each component extruded from `bottom` to `top`.
            void extrude(const BRep2d& region, double bottom, double top, std::vector<Prism>& out) const {
                if (region.loops.empty() || !(top > bottom)) {
                    return;
                }
                BRep2d moved = detail::placedShape(region, _transform);
                if (moved.signedArea() < 0.0) {
                    for (auto& loop : moved.loops) {
                        loop = loop.reversed();
                    }
                }
                for (auto& component : moved.components()) {
                    out.push_back(Prism{std::move(component), bottom, top});
                }
            }

            Result<detail::step::Part> part(std::string name, const Material3d& material, const std::optional<std::string>& stackupColour,
                                            std::vector<std::string> folder = {"PCB"}) const {
                auto look = appearanceOf(material, stackupColour);
                if (!look) {
                    return std::unexpected(look.error());
                }
                auto pbr = pbrOf(material, stackupColour);
                if (!pbr) {
                    return std::unexpected(pbr.error());
                }
                detail::step::Part out;
                out.name = std::move(name);
                out.folder = std::move(folder);
                out.appearance = *look;
                out.pbr = *pbr;
                out.textures = texturesOf(material, stackupColour);
                out.material = material.material;
                out.density = material.density;
                out.fused = _options.fuseShapes;
                return out;
            }

            std::optional<std::string> colourOf(const std::string& layer) const {
                const auto found = _heights.colours.find(layer);
                return found == _heights.colours.end() ? std::nullopt : std::optional<std::string>(found->second);
            }

            Result<void> dielectrics(detail::step::Model& model) const {
                const BoardMaterials& materials = _environment.stylesheet->materials;
                for (std::size_t d = 0; d < _heights.dielectrics.size(); ++d) {
                    const Dielectric& dielectric = _heights.dielectrics[d];
                    auto made = part(std::format("Dielectric {} \u2013 {}", dielectric.above, dielectric.below), dielectric.prepreg ? materials.prepreg : materials.substrate, dielectric.colour);
                    if (!made) {
                        return std::unexpected(made.error());
                    }
                    // The holes through it: every pad's, and with the option the vias' it lies within.
                    // A via ending at a foil sunk into it, its hole through that foil, is
                    // cut through the foil's depth alone (`ending`), unless capped there
                    // with copper, which the foil's own cut takes away.
                    std::vector<BRep2d> cuts;
                    std::vector<std::pair<std::size_t, BRep2d>> ending;
                    for (const Hole& hole : _holes) {
                        if (hole.via) {
                            if (!_options.cutViasInBody) {
                                continue;
                            }
                            const auto [bottom, top] = spanOf(hole);
                            if (dielectric.bottom < bottom - 1e-9 || dielectric.top > top + 1e-9) {
                                for (const std::size_t k : {hole.first, hole.last}) {
                                    if (_heights.hosts[k] == d && !(hole.cappedAt(k) && barrelled(hole))) {
                                        ending.emplace_back(k, drilled(hole));
                                    }
                                }
                                continue;
                            }
                        }
                        cuts.push_back(drilled(hole));
                    }
                    const BRep2d base = _outline.subtracted(BRep2d::united(cuts));
                    // Split where the inner foils sunk into it lie, their copper cut away
                    // there, and where backdrills' cylinders end, each cut away within.
                    const std::vector<const Backdrill*> drills = allBackdrills(true);
                    std::vector<double> levels = {dielectric.bottom, dielectric.top};
                    addStops(levels, drills, dielectric.bottom, dielectric.top);
                    std::vector<std::size_t> foils;
                    for (std::size_t k = 1; k + 1 < _stack.size(); ++k) {
                        const bool holed = std::ranges::any_of(ending, [&](const auto& e) { return e.first == k; });
                        if (_heights.hosts[k] == d && (!_final[k].loops.empty() || holed)) {
                            foils.push_back(k);
                            for (const double level : {_heights.foils[k].first, _heights.foils[k].second}) {
                                levels.push_back(std::clamp(level, dielectric.bottom, dielectric.top));
                            }
                        }
                    }
                    ordered(levels);
                    for (std::size_t i = 0; i + 1 < levels.size(); ++i) {
                        const double middle = (levels[i] + levels[i + 1]) / 2.0;
                        std::vector<BRep2d> pockets = cuttersAt(drills, middle);
                        for (const std::size_t k : foils) {
                            if (middle > _heights.foils[k].first && middle < _heights.foils[k].second) {
                                pockets.push_back(_final[k]);
                                for (const auto& [at, hole] : ending) {
                                    if (at == k) {
                                        pockets.push_back(hole);
                                    }
                                }
                            }
                        }
                        extrude(pockets.empty() ? base : base.subtracted(BRep2d::united(pockets)), levels[i], levels[i + 1], made->solids);
                    }
                    model.parts.push_back(std::move(*made));
                }
                return {};
            }

            /// The parts made so far, by folder and name, in the order made.
            using Parts = std::vector<detail::step::Part>;

            /// The part named `name` in `folder` among `parts`, made on first use.
            Result<detail::step::Part*> partNamed(Parts& parts, const std::vector<std::string>& folder, const std::string& name, const Material3d& material,
                                                  const std::optional<std::string>& colour, bool numbered = false) const {
                const auto found = std::ranges::find_if(parts, [&](const detail::step::Part& p) { return p.folder == folder && p.name == name; });
                if (found != parts.end()) {
                    return &*found;
                }
                auto made = part(name, material, colour, folder);
                if (!made) {
                    return std::unexpected(made.error());
                }
                made->numbered = numbered;
                parts.push_back(std::move(*made));
                return &parts.back();
            }

            /// The copper: a part for each net, its foils, pads and barrels,
            /// and one for each net's via fill.
            Result<void> copper(detail::step::Model& model) const {
                const BoardMaterials& materials = _environment.stylesheet->materials;
                const bool raised = _options.extraPadThickness;
                // Fused, each net's foils, pads and barrels are one solid
                // wherever they touch.
                const bool fused = _options.fuseShapes;
                // Each layer's nets' copper, the nets side by side: a net's
                // shapes united and cut to the layer's final copper (all of
                // it, where the layer has only the one net).
                std::vector<std::vector<BRep2d>> netCopper(_stack.size());
                std::vector<std::pair<std::size_t, const std::vector<BRep2d>*>> shared;
                for (std::size_t k = 0; k < _stack.size(); ++k) {
                    if (_final[k].loops.empty() || _exportedNets[k].size() == 1) {
                        continue;
                    }
                    netCopper[k].resize(_exportedNets[k].size());
                    for (const auto& [net, shapes] : _exportedNets[k]) {
                        shared.emplace_back(k, &shapes);
                    }
                }
                {
                    std::vector<BRep2d> made(shared.size());
                    detail::threadPool().forEach(shared.size(), [&](std::size_t i) {
                        const auto& [k, shapes] = shared[i];
                        made[i] = BRep2d::united(*shapes).intersected(_final[k]);
                    });
                    std::vector<std::size_t> taken(_stack.size(), 0);
                    for (std::size_t i = 0; i < shared.size(); ++i) {
                        const std::size_t k = shared[i].first;
                        netCopper[k][taken[k]++] = std::move(made[i]);
                    }
                }
                Parts nets;
                for (std::size_t k = 0; k < _stack.size(); ++k) {
                    if (_final[k].loops.empty()) {
                        continue;
                    }
                    const auto [bottom, top] = _heights.foils[k];
                    const bool front = k == 0;
                    const bool back = k + 1 == _stack.size();
                    const bool lifted = raised && (front || back) && !_finalPads[k].loops.empty();
                    const bool alone = _exportedNets[k].size() == 1;
                    const std::vector<Backdrill> cylinders = lifted ? sinkCylinders(front) : std::vector<Backdrill>{};
                    std::vector<const Backdrill*> sinksPast;
                    for (const Backdrill& cylinder : cylinders) {
                        sinksPast.push_back(&cylinder);
                    }
                    std::size_t n = 0;
                    for (const auto& [net, shapes] : _exportedNets[k]) {
                        const BRep2d& copper = alone ? _final[k] : netCopper[k][n++];
                        if (copper.loops.empty()) {
                            continue;
                        }
                        auto made = partNamed(nets, netFolder(net), "Copper", materials.copper, std::nullopt, true);
                        if (!made) {
                            return std::unexpected(made.error());
                        }
                        std::vector<Prism>& solids = (*made)->solids;
                        const BRep2d pads = lifted ? (alone ? _finalPads[k] : copper.intersected(_finalPads[k])) : BRep2d{};
                        if (!pads.loops.empty()) {
                            // The pads' extra beyond the foil, less the countersinks there.
                            if (fused) {
                                // The foil whole, and the pads' extra beyond it.
                                extrude(copper, bottom, top, solids);
                                extrudeCut(pads, front ? top : bottom - extraPad, front ? top + extraPad : bottom, sinksPast, solids);
                            } else {
                                extrude(copper.subtracted(pads), bottom, top, solids);
                                extrudeCut(pads, front ? bottom : bottom - extraPad, front ? top + extraPad : top, sinksPast, solids);
                            }
                        } else {
                            extrude(copper, bottom, top, solids);
                        }
                    }
                }
                // Barrels and fill.
                const std::vector<const Backdrill*> drills = allBackdrills(false);
                for (const Hole& hole : _holes) {
                    if (!barrelled(hole)) {
                        continue;
                    }
                    const std::string net = netLabel(hole.net);
                    auto barrel = partNamed(nets, netFolder(net), "Copper", materials.copper, std::nullopt, true);
                    if (!barrel) {
                        return std::unexpected(barrel.error());
                    }
                    const auto [bottom, top] = barrelSpanOf(hole);
                    // Backdrills take away the barrel, and the fill (this library's own
                    // part, which the docs' export does not have), where they reach.
                    extrudeCut(drilled(hole).subtracted(hole.shape).intersected(_outline), bottom, top, drills, (*barrel)->solids);
                    if (hole.filled) {
                        auto fill = partNamed(nets, netFolder(net), "Via Fill", materials.viaFill, std::nullopt, true);
                        if (!fill) {
                            return std::unexpected(fill.error());
                        }
                        extrudeCut(hole.shape.intersected(_outline), bottom, top, drills, (*fill)->solids);
                    }
                }
                // Each net's copper, then its fill.
                std::ranges::stable_sort(nets, {}, [](const detail::step::Part& p) { return std::pair{p.folder, p.name != "Copper"}; });
                std::ranges::move(nets, std::back_inserter(model.parts));
                return {};
            }

            /// The thickness a material gives, else its default's.
            static double thicknessOf(const Material3d& material, const Material3d& fallback) {
                return material.thickness.value_or(fallback.thickness.value_or(0.0));
            }

            /// The finish's layers: none for `None`; the stylesheet's one
            /// `copperSurface` layer when it is not the default, or when the
            /// stackup names no finish or one this library does not know (that
            /// layer's material named for the finish, else `Surface finish`);
            /// else the layers the stackup's `copper_finish` names.
            std::vector<FinishLayer> finishLayersOf() const {
                const BoardMaterials& materials = _environment.stylesheet->materials;
                const BoardMaterials defaults;
                std::optional<std::string> named;
                if (const auto& setup = _board.setup(); setup && setup->stackup && setup->stackup->copperFinish && !setup->stackup->copperFinish->empty()) {
                    named = setup->stackup->copperFinish;
                }
                if (named) {
                    // `None` has none, whatever the stylesheet says.
                    if (auto layers = finishOf(*named); layers && (layers->empty() || materials.copperSurface == defaults.copperSurface)) {
                        return std::move(*layers);
                    }
                }
                FinishLayer one{{}, materials.copperSurface, thicknessOf(materials.copperSurface, defaults.copperSurface)};
                if (!one.material.material) {
                    one.material.material = named && *named != "None" ? *named : std::string("Surface finish");
                }
                return {std::move(one)};
            }

            /// A side's mask thickness: the stylesheet's, else the board's own stored
            /// stackup's (not the default effectiveStackup() makes up), else 0.02 mm.
            double maskThickness(bool front) const {
                const Material3d& material = front ? _environment.stylesheet->materials.maskFront : _environment.stylesheet->materials.maskBack;
                if (material.thickness) {
                    return *material.thickness;
                }
                if (const auto& setup = _board.setup(); setup && setup->stackup) {
                    const std::string_view name = front ? "F.Mask" : "B.Mask";
                    for (const board::StackupLayer& layer : setup->stackup->layers) {
                        if (layer.name == name) {
                            if (const auto thickness = detail::stackupThickness(layer); thickness && *thickness > 0.0) {
                                return *thickness;
                            }
                        }
                    }
                }
                return defaultMaskThickness;
            }

            /// A side's mask, silkscreen, finish and solder.
            Result<void> surfaces(detail::step::Model& model, bool front) const {
                const BoardMaterials& materials = _environment.stylesheet->materials;
                const BoardMaterials defaults;
                const std::size_t k = front ? 0 : _stack.size() - 1;
                const char side = front ? 'F' : 'B';
                // Up and away from the board on this side.
                const double outward = front ? 1.0 : -1.0;
                const double board = front ? _heights.board : 0.0;
                const double copperFace = front ? _heights.foils[k].second : _heights.foils[k].first;
                const auto span = [&](double from, double thickness) {
                    const double to = from + outward * thickness;
                    return std::pair{std::min(from, to), std::max(from, to)};
                };
                const Material3d& maskMaterial = front ? materials.maskFront : materials.maskBack;
                const double mask = maskThickness(front);
                const double raise = _options.pads && _options.extraPadThickness ? extraPad : 0.0;
                const std::vector<FinishLayer> finishLayers = finishLayersOf();
                double finish = 0.0;
                for (const FinishLayer& layer : finishLayers) {
                    finish += layer.thickness;
                }
                const BRep2d& copper = _all[k];
                // Backdrills whose span takes in this face's copper open the mask and
                // silkscreen as a pad's hole does (and the finish and solder, this
                // library's own parts, which the docs' export does not have).
                const BRep2d padHoles = withBackdrills(holesAt(front, true, false), k, front);
                const BRep2d allHoles = withBackdrills(holesAt(front, true, true), k, front);

                std::optional<BRep2d> openings;
                const auto maskImage = [&]() -> Result<BRep2d> {
                    if (!openings && !hasLayer(std::format("{}.Mask", side))) {
                        openings = _outline;  // no mask: all of it exposed
                    }
                    if (!openings) {
                        auto image = detail::plotImage(_board, _environment, std::format("{}.Mask", side), _options.rules.value_or(nullptr));
                        if (!image) {
                            return std::unexpected(image.error());
                        }
                        openings = std::move(*image);
                    }
                    return *openings;
                };

                if (_options.solderMask && hasLayer(std::format("{}.Mask", side))) {
                    auto image = maskImage();
                    if (!image) {
                        return std::unexpected(image.error());
                    }
                    auto made = part(std::format("{}.Mask", side), maskMaterial, colourOf(std::format("{}.Mask", side)), {"PCB", std::format("{}.Mask", side)});
                    if (!made) {
                        return std::unexpected(made.error());
                    }
                    const BRep2d material = _outline.subtracted(*image).subtracted(padHoles);
                    // Over copper and holes, the mask's thickness; elsewhere down to the
                    // dielectric.  A countersink opens the first, all past the copper's
                    // face; of the second, its cone takes what is below the face (cut
                    // from the model's solids) and its cylinder what is past it.
                    const BRep2d raisedArea = copper.united(allHoles);
                    const auto [overBottom, overTop] = span(copperFace, mask);
                    extrude(material.intersected(raisedArea), overBottom, overTop, made->solids);
                    const auto [fillBottom, fillTop] = span(board, std::abs(copperFace - board) + mask);
                    const std::vector<Backdrill> cylinders = sinkCylinders(front);
                    if (cylinders.empty()) {
                        extrude(material.subtracted(raisedArea), fillBottom, fillTop, made->solids);
                    } else {
                        std::vector<const Backdrill*> cuts;
                        for (const Backdrill& cylinder : cylinders) {
                            cuts.push_back(&cylinder);
                        }
                        const BRep2d filling = _outline.subtracted(*image).subtracted(withBackdrills(holesAt(front, true, false), k, std::nullopt));
                        const BRep2d under = copper.united(withBackdrills(holesAt(front, true, true), k, std::nullopt));
                        extrudeCut(filling.subtracted(under), fillBottom, fillTop, cuts, made->solids);
                    }
                    model.parts.push_back(std::move(*made));
                }

                if (_options.silkscreen && hasLayer(std::format("{}.SilkS", side))) {
                    auto image = detail::plotImage(_board, _environment, std::format("{}.SilkS", side), _options.rules.value_or(nullptr));
                    if (!image) {
                        return std::unexpected(image.error());
                    }
                    std::vector<BRep2d> open = {padHoles};
                    for (const Hole& hole : _holes) {
                        if (hole.via && (front ? hole.openFront : hole.openBack) && !_options.fillAllVias && k >= hole.first && k <= hole.last) {
                            open.push_back(drilled(hole));
                        }
                    }
                    BRep2d ink = image->intersected(_outline).subtracted(BRep2d::united(open));
                    const auto [bottom, top] = span(copperFace + outward * mask, thicknessOf(materials.silkscreen, defaults.silkscreen));
                    // Each graphic's ink apart, a footprint's in its
                    // component's folder; what is left over, the board's.
                    const std::string layer = std::format("{}.SilkS", side);
                    Parts inks;
                    const auto add = [&](const std::vector<std::string>& folder, const std::string& name, const BRep2d& region) -> Result<void> {
                        if (region.loops.empty()) {
                            return {};
                        }
                        auto made = partNamed(inks, folder, name, materials.silkscreen, colourOf(layer));
                        if (!made) {
                            return std::unexpected(made.error());
                        }
                        extrude(region, bottom, top, (*made)->solids);
                        return {};
                    };
                    for (const board::Item& item : _board.items()) {
                        if (ink.loops.empty()) {
                            break;
                        }
                        // Rules change no silkscreen.
                        auto shapes = _board.layerShapes(item, layer, _environment, nullptr);
                        if (!shapes || shapes->empty()) {
                            if (!shapes) {
                                return std::unexpected(shapes.error());
                            }
                            continue;
                        }
                        std::vector<BRep2d> drawn;
                        for (const auto& shape : *shapes) {
                            drawn.push_back(shape.shape);
                        }
                        const BRep2d own = BRep2d::united(drawn);
                        if (own.loops.empty() || !boxesMeet(own, ink)) {
                            continue;
                        }
                        const BRep2d mine = ink.intersected(own);
                        const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                        std::vector<std::string> folder = {"PCB", "Silkscreen"};
                        if (footprint) {
                            folder = componentFolder(fieldOf(*footprint, "Reference"));
                            folder.push_back("Silkscreen");
                        }
                        // The item's ink merged, each piece named for the one
                        // graphic it comes from, or `Geometry` for several.
                        for (const BRep2d& piece : mine.components()) {
                            std::vector<std::size_t> from;
                            for (std::size_t i = 0; i < shapes->size(); ++i) {
                                if (boxesMeet(piece, (*shapes)[i].shape)) {
                                    from.push_back(i);
                                }
                            }
                            if (from.size() > 1) {
                                std::erase_if(from, [&](std::size_t i) { return piece.intersected((*shapes)[i].shape).loops.empty(); });
                            }
                            std::string name = "Geometry";
                            if (!from.empty() && std::ranges::all_of(from, [&](std::size_t i) { return (*shapes)[i].child == (*shapes)[from.front()].child; })) {
                                name = labelOf(item, (*shapes)[from.front()].child);
                            }
                            if (auto added = add(folder, name, piece); !added) {
                                return added;
                            }
                        }
                        ink = ink.subtracted(own);
                    }
                    if (auto added = add({"PCB", "Silkscreen"}, "Graphic", ink); !added) {
                        return added;
                    }
                    std::ranges::move(inks, std::back_inserter(model.parts));
                }

                if (_options.copperFinish && !copper.loops.empty() && !finishLayers.empty()) {
                    auto image = maskImage();
                    if (!image) {
                        return std::unexpected(image.error());
                    }
                    const BRep2d exposed = copper.intersected(*image).intersected(_outline).subtracted(allHoles);
                    // Each pad's finish, then each net's on the rest: a body for
                    // each of its layers, stacked from the copper out.
                    Parts finishes;
                    const auto stack = [&](const std::vector<std::string>& folder, const std::string& name, const BRep2d& on, double from) -> Result<void> {
                        double at = from;
                        for (const FinishLayer& layer : finishLayers) {
                            auto made = partNamed(finishes, folder, layer.name.empty() ? name : std::format("{} ({})", name, layer.name), layer.material,
                                                  std::nullopt);
                            if (!made) {
                                return std::unexpected(made.error());
                            }
                            const auto [low, high] = span(at, layer.thickness);
                            extrude(on, low, high, (*made)->solids);
                            at += outward * layer.thickness;
                        }
                        return {};
                    };
                    // The exposed copper on each pad, and on each net's copper
                    // besides, found side by side.
                    const std::vector<Land>& lands = _lands[k];
                    const geo::Box2d exposedBox = exposed.boundingBox();
                    std::vector<BRep2d> onLand(lands.size());
                    detail::threadPool().forEach(lands.size(), [&](std::size_t i) {
                        if (boxesMeet(exposedBox, lands[i].shape.boundingBox())) {
                            onLand[i] = exposed.intersected(lands[i].shape);
                        }
                    });
                    for (std::size_t i = 0; i < lands.size(); ++i) {
                        if (onLand[i].loops.empty()) {
                            continue;
                        }
                        const Land& land = lands[i];
                        std::vector<std::string> folder = componentFolder(land.reference);
                        folder.push_back("Finish");
                        if (auto added = stack(folder, land.pin(), onLand[i], copperFace + outward * raise); !added) {
                            return std::unexpected(added.error());
                        }
                    }
                    const BRep2d rest = exposed.subtracted(_allPads[k]);
                    std::vector<std::pair<const std::string*, const BRep2d*>> nets;
                    for (const auto& [net, region] : _allNets[k]) {
                        nets.emplace_back(&net, &region);
                    }
                    std::vector<BRep2d> onNet(nets.size());
                    detail::threadPool().forEach(nets.size(), [&](std::size_t i) { onNet[i] = nets.size() == 1 ? rest : rest.intersected(*nets[i].second); });
                    for (std::size_t i = 0; i < nets.size(); ++i) {
                        if (onNet[i].loops.empty()) {
                            continue;
                        }
                        if (auto added = stack(netFolder(*nets[i].first), "Finish", onNet[i], copperFace); !added) {
                            return std::unexpected(added.error());
                        }
                    }
                    std::ranges::move(finishes, std::back_inserter(model.parts));
                }

                // The exposed metal's pieces, as the paste's and the
                // through-hole solder's deposits take them; and those pieces
                // a through-hole pad's deposit has, with its place among the
                // deposits.
                std::optional<std::vector<BRep2d>> metal;
                const auto metalPieces = [&]() -> Result<const std::vector<BRep2d>*> {
                    if (!metal) {
                        auto opened = maskImage();
                        if (!opened) {
                            return std::unexpected(opened.error());
                        }
                        metal = copper.intersected(*opened).intersected(_outline).subtracted(allHoles).components();
                    }
                    return &*metal;
                };
                std::map<std::size_t, std::size_t> claimed;
                const double solderFrom = copperFace + outward * (raise + (_options.copperFinish ? finish : 0.0));
                if (_options.solderThroughHole && std::ranges::any_of(_holes, [&](const Hole& h) { return h.componentFront && *h.componentFront != front; })) {
                    auto pieces = metalPieces();
                    if (!pieces) {
                        return std::unexpected(pieces.error());
                    }
                    // The barrel runs to the same height on the other side.
                    const std::size_t other = front ? _stack.size() - 1 : 0;
                    const double otherFace = front ? _heights.foils[other].first : _heights.foils[other].second;
                    const double otherFrom = otherFace - outward * (raise + (_options.copperFinish ? finish : 0.0));
                    if (auto added = throughHoleSolder(model, **pieces, k, front, solderFrom, std::abs(solderFrom - otherFrom),
                                                       thicknessOf(materials.solder, defaults.solder), claimed);
                        !added) {
                        return added;
                    }
                }

                if (_options.solder && hasLayer(std::format("{}.Paste", side))) {
                    auto image = detail::plotImage(_board, _environment, std::format("{}.Paste", side), _options.rules.value_or(nullptr));
                    if (!image) {
                        return std::unexpected(image.error());
                    }
                    const double from = copperFace + outward * (raise + (_options.copperFinish ? finish : 0.0));
                    const double stencil = thicknessOf(materials.solder, defaults.solder);
                    const auto [bottom, top] = span(from, stencil);
                    // The stencil's apertures reach past the layer's openings
                    // by the stylesheet's margin.
                    const BRep2d printed = materials.pasteMargin == 0.0 ? std::move(*image) : image->expanded(materials.pasteMargin);
                    // Each piece named for the pad it lies on, else the net's
                    // copper it lies on, else the board.
                    Parts pastes;
                    const std::vector<BRep2d> pieces = printed.intersected(_outline).subtracted(allHoles).components();
                    // Where each piece's solids are: its part in `pastes`, and
                    // the first and end of its solids there.
                    std::vector<std::array<std::size_t, 3>> placed;
                    std::vector<std::pair<std::vector<std::string>, std::string>> namedAs(pieces.size());
                    detail::threadPool().forEach(pieces.size(), [&](std::size_t p) {
                        const BRep2d& piece = pieces[p];
                        const geo::Box2d box = piece.boundingBox();
                        auto& [folder, name] = namedAs[p];
                        name = "Paste";
                        for (const Land& land : _lands[k]) {
                            if (boxesMeet(box, land.shape.boundingBox()) && !piece.intersected(land.shape).loops.empty()) {
                                folder = componentFolder(land.reference);
                                folder.push_back("Paste");
                                name = land.pin();
                                break;
                            }
                        }
                        for (const auto& [net, region] : _allNets[k]) {
                            if (!folder.empty()) {
                                break;
                            }
                            if (!net.empty() && boxesMeet(box, region.boundingBox()) && !piece.intersected(region).loops.empty()) {
                                folder = netFolder(net);
                            }
                        }
                        if (folder.empty()) {
                            folder = {"PCB"};
                        }
                    });
                    for (std::size_t p = 0; p < pieces.size(); ++p) {
                        const BRep2d& piece = pieces[p];
                        const auto& [folder, name] = namedAs[p];
                        auto made = partNamed(pastes, folder, name, materials.solder, std::nullopt);
                        if (!made) {
                            return std::unexpected(made.error());
                        }
                        const std::size_t first = (*made)->solids.size();
                        extrude(piece, bottom, top, (*made)->solids);
                        placed.push_back({static_cast<std::size_t>(*made - pastes.data()), first, (*made)->solids.size()});
                    }
                    if (_deposits) {
                        auto exposed = metalPieces();
                        if (!exposed) {
                            return std::unexpected(exposed.error());
                        }
                        addDeposits(pieces, placed, model.parts.size(), **exposed, claimed, k, from, front, stencil);
                    }
                    std::ranges::move(pastes, std::back_inserter(model.parts));
                }
                return {};
            }

            /// Solder on the plated through-hole pads (Hole::componentFront)
            /// whose components stand on the other side from the face of copper
            /// layer `k`, whose exposed metal is in the pieces `metal` (in board
            /// coordinates): a washer as thick as the `stencil` on each pad's
            /// metal, standing on it at `face`, in a part of its own; and, where
            /// deposits are gathered, a deposit to melt, its barrel running
            /// `depth` into the board.  Each piece of metal a deposit takes is
            /// noted in `claimed`, with the deposit's place.  A pad whose metal
            /// is joined to another's is told of, and its washer left as it is.
            Result<void> throughHoleSolder(detail::step::Model& model, const std::vector<BRep2d>& metal, std::size_t k, bool front, double face, double depth,
                                           double stencil, std::map<std::size_t, std::size_t>& claimed) const {
                const BoardMaterials& materials = _environment.stylesheet->materials;
                const double outward = front ? 1.0 : -1.0;
                const double bottom = std::min(face, face + outward * stencil);
                const double top = std::max(face, face + outward * stencil);
                const auto warn = [&](std::string reference, Point2d at, std::string problem) {
                    if (_warnings) {
                        _warnings->push_back(board::StepWarning{std::move(reference), at, {}, std::move(problem)});
                    }
                };
                const auto padName = [](const std::string& number) { return number.empty() ? std::string("a pad") : std::format("pad {}", number); };
                // Each pad's washer: its part in `solders`, and the first and end
                // of its solids there.
                struct Washer {
                    std::size_t hole = 0;
                    std::size_t piece = 0;
                    std::array<std::size_t, 3> solids{};
                };
                Parts solders;
                std::vector<Washer> washers;
                std::map<std::size_t, std::size_t> holesOn;
                for (std::size_t h = 0; h < _holes.size(); ++h) {
                    const Hole& hole = _holes[h];
                    if (!hole.componentFront || *hole.componentFront == front) {
                        continue;
                    }
                    const BRep2d drill = drilled(hole);
                    const geo::Box2d box = drill.boundingBox();
                    const Point2d centre((box.min().x() + box.max().x()) / 2.0, (box.min().y() + box.max().y()) / 2.0);
                    // The piece of exposed metal ringing its hole.
                    const BRep2d around = drill.expanded(0.01);
                    std::optional<std::size_t> on;
                    for (std::size_t m = 0; m < metal.size() && !on; ++m) {
                        if (boxesMeet(around, metal[m]) && !around.intersected(metal[m]).loops.empty()) {
                            on = m;
                        }
                    }
                    if (!on) {
                        warn(hole.reference, centre, std::format("{} has no exposed metal on the {} for its solder", padName(hole.number), front ? "front" : "back"));
                        continue;
                    }
                    ++holesOn[*on];
                    // Its own pad's of that metal.
                    BRep2d washer = metal[*on];
                    for (const Land& land : _lands[k]) {
                        if (land.reference == hole.reference && land.number == hole.number && boxesMeet(land.shape, drill) &&
                            !land.shape.intersected(around).loops.empty()) {
                            washer = washer.intersected(land.shape);
                            break;
                        }
                    }
                    std::vector<std::string> folder = componentFolder(hole.reference);
                    folder.push_back("Solder");
                    auto made = partNamed(solders, folder, hole.number.empty() ? std::string("Pin") : std::format("Pin {}", hole.number), materials.solder,
                                          std::nullopt);
                    if (!made) {
                        return std::unexpected(made.error());
                    }
                    const std::size_t first = (*made)->solids.size();
                    extrude(washer, bottom, top, (*made)->solids);
                    washers.push_back({h, *on, {static_cast<std::size_t>(*made - solders.data()), first, (*made)->solids.size()}});
                }
                if (_deposits) {
                    for (const Washer& washer : washers) {
                        const Hole& hole = _holes[washer.hole];
                        const BRep2d& piece = metal[washer.piece];
                        const geo::Box2d box = hole.shape.boundingBox();
                        const Point2d centre((box.min().x() + box.max().x()) / 2.0, (box.min().y() + box.max().y()) / 2.0);
                        const std::string name = padName(hole.number);
                        // Joined to another pad's metal: as paste joining
                        // pieces of metal, left as it is.
                        std::vector<std::string> others;
                        for (const Land& land : _lands[k]) {
                            if ((land.reference != hole.reference || land.number != hole.number) && boxesMeet(land.shape, piece) &&
                                !land.shape.intersected(piece).loops.empty()) {
                                std::string other = padName(land.number);
                                if (land.reference != hole.reference && !land.reference.empty()) {
                                    other += " of " + land.reference;
                                }
                                if (std::ranges::find(others, other) == others.end()) {
                                    others.push_back(std::move(other));
                                }
                            }
                        }
                        if (holesOn[washer.piece] > 1 && others.empty()) {
                            others.push_back("another hole");
                        }
                        if (!others.empty()) {
                            std::string list;
                            for (std::size_t i = 0; i < others.size(); ++i) {
                                list += (i == 0 ? "" : i + 1 == others.size() ? " and " : ", ") + others[i];
                            }
                            warn(hole.reference, centre, std::format("the solder on {} is left as printed: its metal joins that of {}", name, list));
                            continue;
                        }
                        const auto upright = [&](const BRep2d& shape) {
                            BRep2d moved = detail::placedShape(shape, _transform);
                            if (moved.signedArea() < 0.0) {
                                for (auto& loop : moved.loops) {
                                    loop = loop.reversed();
                                }
                            }
                            return moved;
                        };
                        detail::reflow::Deposit deposit;
                        // The hole filled.
                        deposit.region = upright(piece.united(drilled(hole)));
                        deposit.face = face;
                        deposit.front = front;
                        deposit.volume = 0.0;
                        for (std::size_t solid = washer.solids[1]; solid < washer.solids[2]; ++solid) {
                            deposit.paste.emplace_back(model.parts.size() + washer.solids[0], solid);
                        }
                        deposit.reference = hole.reference;
                        deposit.position = centre;
                        deposit.pads = name;
                        deposit.hole = detail::reflow::Deposit::Hole{upright(hole.shape), depth};
                        claimed[washer.piece] = _deposits->size();
                        _deposits->push_back(std::move(deposit));
                    }
                }
                std::ranges::move(solders, std::back_inserter(model.parts));
                return {};
            }

            /// The deposits of the paste `pieces` on the face of copper layer
            /// `k` whose exposed metal is in the pieces `metal` (in board
            /// coordinates), the solder standing on it at `face`; each piece's
            /// solids at `placed`, by part (counted from `firstPart` in
            /// Model::parts) and range.  Paste that joins pieces of metal, or
            /// lies on none, is told of and left as printed.  Paste on a piece
            /// of metal a through-hole pad's deposit has (in `claimed`) adds to
            /// that deposit.
            void addDeposits(const std::vector<BRep2d>& pieces, const std::vector<std::array<std::size_t, 3>>& placed, std::size_t firstPart,
                             const std::vector<BRep2d>& metal, const std::map<std::size_t, std::size_t>& claimed, std::size_t k, double face, bool front,
                             double stencil) const {
                const SolderReflow& reflow = _environment.stylesheet->materials.reflow;
                // The metal each piece lies on, and the pieces of metal that
                // paste joins, merged.
                std::vector<std::vector<std::size_t>> on(pieces.size());
                std::vector<std::size_t> root(metal.size());
                std::iota(root.begin(), root.end(), std::size_t{0});
                const auto find = [&](std::size_t i) {
                    while (root[i] != i) {
                        i = root[i] = root[root[i]];
                    }
                    return i;
                };
                std::vector<geo::Box2d> metalBoxes;
                for (const BRep2d& region : metal) {
                    metalBoxes.push_back(region.boundingBox());
                }
                detail::threadPool().forEach(pieces.size(), [&](std::size_t p) {
                    const geo::Box2d box = pieces[p].boundingBox();
                    for (std::size_t m = 0; m < metal.size(); ++m) {
                        if (boxesMeet(box, metalBoxes[m]) && !pieces[p].intersected(metal[m]).loops.empty()) {
                            on[p].push_back(m);
                        }
                    }
                });
                for (std::size_t p = 0; p < pieces.size(); ++p) {
                    for (const std::size_t m : on[p]) {
                        root[find(m)] = find(on[p].front());
                    }
                }
                // What a piece of metal is called: its pads, else its net's
                // copper.
                const auto describe = [&](const BRep2d& region, std::string& reference) {
                    std::vector<std::string> names;
                    for (const Land& land : _lands[k]) {
                        if (boxesMeet(region, land.shape) && !region.intersected(land.shape).loops.empty()) {
                            if (reference.empty()) {
                                reference = land.reference;
                            }
                            std::string name = land.number.empty() ? std::string("a pad") : std::format("pad {}", land.number);
                            if (land.reference != reference && !land.reference.empty()) {
                                name += " of " + land.reference;
                            }
                            if (std::ranges::find(names, name) == names.end()) {
                                names.push_back(std::move(name));
                            }
                        }
                    }
                    if (names.empty()) {
                        names.push_back("copper");
                    }
                    std::string out;
                    for (std::size_t i = 0; i < names.size(); ++i) {
                        out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
                    }
                    return out;
                };
                const auto netsOf = [&](const BRep2d& region) {
                    std::vector<std::string> nets;
                    for (const auto& [net, copper] : _allNets[k]) {
                        if (!net.empty() && boxesMeet(region, copper) && !region.intersected(copper).loops.empty()) {
                            nets.push_back(net);
                        }
                    }
                    return nets;
                };
                const auto centreOf = [](const BRep2d& region) {
                    const auto box = region.boundingBox();
                    return Point2d{(box.min().x() + box.max().x()) / 2.0, (box.min().y() + box.max().y()) / 2.0};
                };
                const auto warn = [&](std::string reference, Point2d at, std::string problem) {
                    if (_warnings) {
                        _warnings->push_back(board::StepWarning{std::move(reference), at, {}, std::move(problem)});
                    }
                };
                std::map<std::size_t, std::vector<std::size_t>> groups;
                for (std::size_t p = 0; p < pieces.size(); ++p) {
                    if (on[p].empty()) {
                        std::string reference;
                        describe(pieces[p], reference);
                        warn(reference, centreOf(pieces[p]), "solder paste lies on no exposed metal, so is left as printed");
                        continue;
                    }
                    groups[find(on[p].front())].push_back(p);
                }
                for (const auto& [group, members] : groups) {
                    std::vector<std::size_t> joined;
                    for (std::size_t m = 0; m < metal.size(); ++m) {
                        if (find(m) == group) {
                            joined.push_back(m);
                        }
                    }
                    if (joined.size() > 1) {
                        std::vector<BRep2d> regions;
                        std::vector<std::string> nets;
                        for (const std::size_t m : joined) {
                            regions.push_back(metal[m]);
                            for (std::string& net : netsOf(metal[m])) {
                                if (std::ranges::find(nets, net) == nets.end()) {
                                    nets.push_back(std::move(net));
                                }
                            }
                        }
                        const BRep2d all = BRep2d::united(regions);
                        std::string reference;
                        const std::string names = describe(all, reference);
                        std::string problem = std::format("solder paste joins the metal of {}", names);
                        if (nets.size() > 1) {
                            std::string list;
                            for (std::size_t i = 0; i < nets.size(); ++i) {
                                list += (i == 0 ? "" : i + 1 == nets.size() ? " and " : ", ") + nets[i];
                            }
                            problem += std::format(": melted, it would bridge {}", list);
                        }
                        warn(reference, centreOf(all), problem + "; it is left as printed");
                        continue;
                    }
                    if (const auto taken = claimed.find(joined.front()); taken != claimed.end()) {
                        detail::reflow::Deposit& deposit = (*_deposits)[taken->second];
                        for (const std::size_t p : members) {
                            deposit.volume += std::abs(pieces[p].signedArea()) * stencil * reflow.metalFraction * reflow.transfer;
                            for (std::size_t solid = placed[p][1]; solid < placed[p][2]; ++solid) {
                                deposit.paste.emplace_back(firstPart + placed[p][0], solid);
                            }
                        }
                        continue;
                    }
                    detail::reflow::Deposit deposit;
                    const BRep2d& region = metal[joined.front()];
                    const auto upright = [&](const BRep2d& shape) {
                        BRep2d moved = detail::placedShape(shape, _transform);
                        if (moved.signedArea() < 0.0) {
                            for (auto& loop : moved.loops) {
                                loop = loop.reversed();
                            }
                        }
                        return moved;
                    };
                    // The open vias in it (a hole of its own, a via's or a
                    // via in a pad's, neither filled nor capped here), whose
                    // barrels draw the solder down: each one's bore, and how
                    // far it runs into the board from the solder's face to
                    // the copper's far face; the metal taken with them filled.
                    BRep2d filled = region;
                    for (const Hole& hole : _holes) {
                        if (!hole.plated || !(hole.via || hole.inPad) || hole.filled || k < hole.first || k > hole.last || hole.cappedAt(k)) {
                            continue;
                        }
                        const BRep2d drill = drilled(hole);
                        if (!boxesMeet(drill, region)) {
                            continue;
                        }
                        BRep2d merged = filled.united(drill);
                        if (merged.components().size() != 1 || merged.loops.size() >= filled.loops.size()) {
                            continue;
                        }
                        const auto [bottom, top] = barrelSpanOf(hole);
                        const double depth = std::abs(face - (front ? bottom : top));
                        if (depth > 0.0) {
                            deposit.vias.push_back(detail::reflow::Deposit::Hole{upright(hole.shape), depth});
                            filled = std::move(merged);
                        }
                    }
                    deposit.region = upright(filled);
                    deposit.face = face;
                    deposit.front = front;
                    double area = 0.0;
                    for (const std::size_t p : members) {
                        area += std::abs(pieces[p].signedArea());
                        for (std::size_t solid = placed[p][1]; solid < placed[p][2]; ++solid) {
                            deposit.paste.emplace_back(firstPart + placed[p][0], solid);
                        }
                    }
                    deposit.volume = area * stencil * reflow.metalFraction * reflow.transfer;
                    deposit.pads = describe(region, deposit.reference);
                    deposit.position = centreOf(region);
                    _deposits->push_back(std::move(deposit));
                }
            }

            bool hasLayer(const std::string& name) const {
                return std::ranges::any_of(_board.layers(), [&](const board::LayerDefinition& layer) { return layer.name == name; });
            }

            const Board& _board;
            const Environment& _environment;
            const board::StepOptions& _options;
            std::vector<board::StepWarning>* _warnings;
            std::vector<detail::reflow::Deposit>* _deposits = nullptr;
            std::vector<std::string> _stack;
            Heights _heights;
            /// The copper layers' distances from each face, as the DRC measures them, once a
            /// counterbore asks.
            std::optional<detail::LayerDepths> _depths;
            Matrix3x3d _transform;
            BRep2d _outline;
            /// By stack position: all of the copper (outer layers only), all of the pads'
            /// (outer layers only), what is exported, and the pads' of that.
            std::vector<BRep2d> _all;
            std::vector<BRep2d> _allPads;
            std::vector<BRep2d> _exported;
            std::vector<BRep2d> _exportedPads;
            /// What is exported, holes cut and clipped to the outline, and the pads' of that.
            std::vector<BRep2d> _final;
            /// Each layer's exported copper by net, and on the outer layers
            /// all of it by net, and the pads' lands.
            std::vector<std::map<std::string, std::vector<BRep2d>>> _exportedNets;
            std::vector<std::map<std::string, BRep2d>> _allNets;
            std::vector<std::vector<Land>> _lands;
            std::vector<BRep2d> _finalPads;
            std::vector<Hole> _holes;
        };

        std::string isoTime(std::chrono::system_clock::time_point when) {
            const std::time_t seconds = std::chrono::system_clock::to_time_t(when);
            std::tm utc{};
#ifdef _WIN32
            gmtime_s(&utc, &seconds);
#else
            gmtime_r(&seconds, &utc);
#endif
            return std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}", utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec);
        }

        /// `text` gzipped.
        Result<std::vector<std::uint8_t>> gzipped(const std::string& text) {
            z_stream stream{};
            if (deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, 15 + 16, 9, Z_DEFAULT_STRATEGY) != Z_OK) {
                return std::unexpected(Error{ErrorCode::IoError, "cannot start compressing the STEP file"});
            }
            std::vector<std::uint8_t> out(deflateBound(&stream, static_cast<uLong>(text.size())) + 64);
            stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(text.data()));
            stream.avail_in = static_cast<uInt>(text.size());
            stream.next_out = out.data();
            stream.avail_out = static_cast<uInt>(out.size());
            const int done = deflate(&stream, Z_FINISH);
            const std::size_t written = stream.total_out;
            deflateEnd(&stream);
            if (done != Z_STREAM_END) {
                return std::unexpected(Error{ErrorCode::IoError, "cannot compress the STEP file"});
            }
            out.resize(written);
            return out;
        }

    }  // namespace

    Result<std::vector<std::uint8_t>> Board::stepData(const Environment& environment, const CustomRules* rules, const board::StepOptions& given,
                                                      std::vector<board::StepWarning>* warnings) const {
        board::StepOptions options = given;
        options.rules = given.rules.value_or(rules);
        if (options.platingThickness < 0.0) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the plating thickness is negative"});
        }
        detail::Prepared prepared;
        if (auto ready = detail::prepareFabrication(*this, environment, false, nullptr, options.variant, prepared); !ready) {
            return std::unexpected(ready.error());
        }
        exportLogger.info("Generating CAD model");
        Builder builder(*this, prepared.environment, options, warnings);
        auto model = builder.build();
        if (!model) {
            return std::unexpected(model.error());
        }
        model->name = options.name.value_or("board");
        model->fileName = model->name;
        model->timeStamp = isoTime(options.creationDate.value_or(std::chrono::system_clock::now()));
        std::vector<std::size_t> uncut;
        const std::string text = detail::step::write(*model, warnings ? &uncut : nullptr);
        std::ranges::sort(uncut);
        uncut.erase(std::unique(uncut.begin(), uncut.end()), uncut.end());
        for (const std::size_t k : uncut) {
            warnings->push_back(builder.uncut(k));
        }
        if (options.compressed) {
            return gzipped(text);
        }
        return std::vector<std::uint8_t>(text.begin(), text.end());
    }

    namespace {

        /// The board's model meshed as `options` say (Board::scene3d()),
        /// telling what is left out in `warnings`.
        Result<detail::gltf::Scene> meshedScene(const Board& board, const Environment& environment, const CustomRules* rules, const board::MeshOptions& options,
                                                std::vector<board::StepWarning>* warnings) {
            if (!(options.maxError > 0.0)) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, "the maximum error is not positive"});
            }
            if (options.model.platingThickness < 0.0) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, "the plating thickness is negative"});
            }
            board::StepOptions step = options.model;
            step.rules = step.rules.value_or(rules);
            detail::Prepared prepared;
            if (auto ready = detail::prepareFabrication(board, environment, false, nullptr, step.variant, prepared); !ready) {
                return std::unexpected(ready.error());
            }
            if (options.meltSolder && !(options.solderMaxError > 0.0)) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, "the molten solder's maximum error is not positive"});
            }
            exportLogger.info("Generating CAD model");
            Builder builder(board, prepared.environment, step, warnings);
            std::optional<detail::gltf::Melting> melting;
            if (options.meltSolder && (step.solder || step.solderThroughHole)) {
                melting.emplace();
                builder.gatherDeposits(&melting->deposits);
            }
            auto model = builder.build();
            if (!model) {
                return std::unexpected(model.error());
            }
            model->name = step.name.value_or("board");
            std::vector<detail::gltf::Unmelted> unmelted;
            if (melting) {
                // ℓ = √(γ/ρg), in millimetres: γ in N/m, ρ in g/cm³.
                const SolderReflow& reflow = prepared.environment.stylesheet->materials.reflow;
                constexpr double gravity = 9.80665;
                const double weight = reflow.liquidDensity * 1000.0 * gravity;
                melting->physics.capillaryLength = weight > 0.0 ? std::sqrt(reflow.surfaceTension / weight) * 1000.0 : 0.0;
                melting->physics.contactAngle = reflow.contactAngle * std::numbers::pi / 180.0;
                melting->physics.maxError = options.solderMaxError;
                if (!melting->deposits.empty()) {
                    exportLogger.info("Melting {} deposits of solder paste", melting->deposits.size());
                }
            }
            std::vector<std::size_t> uncut;
            std::vector<detail::gltf::ComponentProblem> problems;
            std::vector<std::string> textureProblems;
            exportLogger.info("Triangulating model");
            detail::gltf::Scene scene =
                detail::gltf::build(*model, options.maxError, options.estimateMaterials, warnings ? &uncut : nullptr, warnings ? &problems : nullptr,
                                    melting ? &*melting : nullptr, &unmelted, &textureProblems, options.imageCache ? &*options.imageCache : nullptr);
            scene.scene.frame = builder.sceneFrame();
            if (warnings) {
                for (std::string& problem : textureProblems) {
                    warnings->push_back(board::StepWarning{{}, {}, {}, "an image is left unmapped: " + std::move(problem)});
                }
            }
            if (warnings && melting) {
                for (const auto& [index, problem, melted] : unmelted) {
                    const detail::reflow::Deposit& deposit = melting->deposits[index];
                    warnings->push_back(board::StepWarning{deposit.reference, deposit.position, {},
                                                           melted ? std::format("the solder on {} {}", deposit.pads, problem)
                                                                  : std::format("the solder on {} is left as printed: {}", deposit.pads, problem)});
                }
            }
            std::ranges::sort(uncut);
            uncut.erase(std::unique(uncut.begin(), uncut.end()), uncut.end());
            for (const std::size_t k : uncut) {
                warnings->push_back(builder.uncut(k));
            }
            // What a model's file holds that cannot be meshed, told once, at the
            // first footprint using it.
            for (const auto& [component, problem] : problems) {
                const auto& instances = model->components[component].instances;
                if (!instances.empty()) {
                    const detail::step::Instance& first = instances.front();
                    warnings->push_back(board::StepWarning{first.designator, first.position, first.model, problem});
                }
            }
            return scene;
        }

    }  // namespace

    Result<board::Scene3d> Board::scene3d(const Environment& environment, const CustomRules* rules, const board::MeshOptions& options,
                                           std::vector<board::StepWarning>* warnings) const {
        auto scene = meshedScene(*this, environment, rules, options, warnings);
        if (!scene) {
            return std::unexpected(scene.error());
        }
        // Closed only where the triangles are: a model's file may say a shell
        // is closed that is not, or hold a face that could not be meshed.
        std::vector<board::SceneMesh>& meshes = scene->scene.meshes;
        detail::threadPool().forEach(meshes.size(), [&](std::size_t i) { meshes[i].closed = meshes[i].closed && detail::gltf::closes(meshes[i]); });
        return std::move(scene->scene);
    }

    Result<std::vector<std::uint8_t>> Board::gltfData(const Environment& environment, const CustomRules* rules, const board::GltfOptions& options,
                                                      std::vector<board::StepWarning>* warnings) const {
        auto scene = meshedScene(*this, environment, rules, options, warnings);
        if (!scene) {
            return std::unexpected(scene.error());
        }
        return detail::gltf::serialise(std::move(*scene), options.binary);
    }

    Result<void> Board::exportGltf(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules, const board::GltfOptions& options,
                                   std::vector<board::StepWarning>* warnings) const {
        board::GltfOptions named = options;
        if (!named.model.name) {
            named.model.name = outPath.stem().string();
        }
        std::string extension = outPath.extension().string();
        std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (extension == ".gltf") {
            named.binary = false;
        } else if (extension == ".glb") {
            named.binary = true;
        }
        auto data = gltfData(environment, rules, named, warnings);
        if (!data) {
            return std::unexpected(data.error());
        }
        return detail::writeFileAtomically(outPath, std::string(data->begin(), data->end()));
    }

    Result<void> Board::exportStep(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules, const board::StepOptions& options,
                                   std::vector<board::StepWarning>* warnings) const {
        board::StepOptions named = options;
        if (!named.name) {
            named.name = outPath.stem().string();
        }
        auto data = stepData(environment, rules, named, warnings);
        if (!data) {
            return std::unexpected(data.error());
        }
        return detail::writeFileAtomically(outPath, std::string(data->begin(), data->end()));
    }

}  // namespace qicad
