// Measuring and outlining text in outline fonts: finding a face by name (in
// given paths, then through Fontconfig), laying text out in it with FreeType
// and HarfBuzz, and tracing its glyphs' outlines, flattened into polygons or
// kept as curves.  KiCad's stroke font names are set in the default font
// compiled into the library (Inductance), or an installed KiCadFont, whose
// glyphs are stroked along the centre lines in their SVG tables, when they
// have them, at the text's thickness.  Characters a face lacks are taken from
// the default font, else from the installed face Fontconfig picks for them,
// else drawn as the face's missing-glyph glyph.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Detail/Paths.hpp"
#include "Detail/Reader.hpp"
#include "Detail/Shapes.hpp"
#include "Detail/SvgGlyphs.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Geometry/BRep.hpp"

#if KICAD_RW_WITH_FONTS
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include FT_SFNT_NAMES_H
#include FT_TRUETYPE_IDS_H
#include FT_TRUETYPE_TABLES_H
#include <hb-ft.h>
#include <hb.h>
#endif

namespace kicad {

#if KICAD_RW_WITH_FONTS
    namespace detail {
        // The default font's file, generated from src/Fonts/Inductance.otf.
        extern const unsigned char defaultFont[];
        extern const std::size_t defaultFontSize;
    }  // namespace detail
#endif

    namespace {

        namespace fs = std::filesystem;

        std::unexpected<Error> failure(ErrorCode code, std::string message) {
            return std::unexpected(Error{code, std::move(message)});
        }

        /// The family name of the default font compiled into the library.
        constexpr std::string_view defaultFontName = "Inductance";

        /// The family an installed outline copy of KiCad's stroke font goes
        /// by, used for `KiCad Font` when it is found.
        constexpr std::string_view kicadFontName = "KiCadFont";

        /// How a font's face is found: the default font for no face (or an
        /// empty one), `Default Font` and its own name; KiCadFont, if
        /// installed, else the default font, for `KiCad Font`; any other face
        /// by its name alone.
        struct FaceRequest {
            std::string name;
            bool fallBackToDefault = false;  ///< A stroke font: its glyphs' centre lines are stroked.
        };

        FaceRequest faceRequest(const std::optional<std::string>& face) {
            if (!face || face->empty() || *face == "Default Font") {
                return {std::string(defaultFontName), true};
            }
            if (*face == "KiCad Font") {
                return {std::string(kicadFontName), true};
            }
            return {*face, *face == defaultFontName};
        }

        /// The tolerance curves are flattened within by Text::polygons, as a
        /// fraction of the font size: a micrometre in millimetre-high text,
        /// far below what a board or a plot resolves.
        constexpr double polygonTolerance = 0.001;

        /// What of the glyphs' outlines layOut keeps: none, contours with
        /// curves flattened within `tolerance` (a fraction of the em), or
        /// loops of lines and cubic Béziers that follow them exactly.
        struct Outlines {
            enum class Kind {
                None,
                Polygons,
                Curves
            };
            Kind kind = Kind::None;
            double tolerance = 0.0;
            bool centreLines = false;  ///< Glyphs' centre lines, where the face's SVG table has them.
        };

        /// A glyph drawn as strokes, in font units: where its origin is on
        /// its line, and its centre lines, open or closed, with its origin at
        /// the origin.
        struct StrokedGlyph {
            geo::Vector<2, double> origin;
            std::vector<geo::BRep2d::Loop> centreLines;
        };

        /// One line of laid-out text, in font units: its advance and, when
        /// outlines were asked for, its glyphs' contours (or loops) with the
        /// line's start on the baseline at the origin and y up.
        struct LaidOutLine {
            double width = 0.0;
            std::vector<geo::Polygon2d> contours;
            std::vector<geo::BRep2d::Loop> loops;
            std::vector<StrokedGlyph> strokedGlyphs;  ///< Of glyphs drawn as strokes.
        };

        /// `text`, split at `\n` (with a `\r` before it dropped), laid out in
        /// the face at `location`, in font units: the face's vertical metrics
        /// and each line, with the glyph outlines `outlines` asks for.
        struct Layout {
            double width = 0.0;  ///< The advance of the widest line.
            double ascender = 0.0;
            double descender = 0.0;
            double lineHeight = 0.0;
            double unitsPerEm = 0.0;
            double strokeWidth = 0.0;  ///< The width the centre lines are drawn with in the face.
            std::vector<LaidOutLine> lines;
        };

        /// `loop` run the other way round: its edges in reverse order, each
        /// reversed.  Only lines and Béziers are expected.
        void reverseLoop(geo::BRep2d::Loop& loop) {
            std::ranges::reverse(loop.edges);
            for (auto& edge : loop.edges) {
                if (auto* line = std::get_if<geo::Line2d>(&edge)) {
                    std::swap(line->start, line->end);
                } else if (auto* curve = std::get_if<geo::Bezier2d>(&edge)) {
                    std::swap(curve->start, curve->end);
                    std::swap(curve->control1, curve->control2);
                }
            }
        }

#if KICAD_RW_WITH_FONTS

        struct LibraryDeleter {
            void operator()(FT_Library library) const noexcept { FT_Done_FreeType(library); }
        };

        struct FaceDeleter {
            void operator()(FT_Face face) const noexcept { FT_Done_Face(face); }
        };

        struct HarfBuzzFontDeleter {
            void operator()(hb_font_t* font) const noexcept { hb_font_destroy(font); }
        };

        struct BufferDeleter {
            void operator()(hb_buffer_t* buffer) const noexcept { hb_buffer_destroy(buffer); }
        };

        struct PatternDeleter {
            void operator()(FcPattern* pattern) const noexcept { FcPatternDestroy(pattern); }
        };

        using LibraryPtr = std::unique_ptr<FT_LibraryRec_, LibraryDeleter>;
        using FacePtr = std::unique_ptr<FT_FaceRec_, FaceDeleter>;
        using HarfBuzzFontPtr = std::unique_ptr<hb_font_t, HarfBuzzFontDeleter>;
        using BufferPtr = std::unique_ptr<hb_buffer_t, BufferDeleter>;
        using PatternPtr = std::unique_ptr<FcPattern, PatternDeleter>;

        /// A face in a font file: the file and the face's index in it (for a
        /// collection, or a named instance of a variable font).
        struct FaceLocation {
            fs::path file;
            FT_Long index = 0;
            std::span<const unsigned char> memory;  ///< In place of `file`, when not empty.
        };

        FacePtr openFace(FT_Library library, const FaceLocation& location) {
            FT_Face face = nullptr;
            if (!location.memory.empty()) {
                if (FT_New_Memory_Face(library, location.memory.data(), static_cast<FT_Long>(location.memory.size()), location.index, &face) != 0) {
                    return nullptr;
                }
                return FacePtr(face);
            }
            if (FT_New_Face(library, detail::toUtf8(location.file).c_str(), location.index, &face) != 0) {
                return nullptr;
            }
            return FacePtr(face);
        }

        bool equalsIgnoringAsciiCase(std::string_view a, std::string_view b) {
            const auto lower = [](char c) {
                return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
            };
            return std::ranges::equal(a, b, [&](char x, char y) { return lower(x) == lower(y); });
        }

        void appendUtf8(std::string& out, char32_t cp) {
            if (cp < 0x80) {
                out.push_back(static_cast<char>(cp));
            } else if (cp < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp < 0x10000) {
                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        }

        /// An SFNT name record as UTF-8: Unicode records are UTF-16BE, and
        /// Macintosh Roman records are kept only when they are ASCII.
        std::optional<std::string> decodeName(const FT_SfntName& name) {
            std::string out;
            const bool unicode = name.platform_id == TT_PLATFORM_APPLE_UNICODE ||
                                 (name.platform_id == TT_PLATFORM_MICROSOFT && (name.encoding_id == TT_MS_ID_UNICODE_CS || name.encoding_id == TT_MS_ID_UCS_4));
            if (unicode) {
                for (FT_UInt i = 0; i + 1 < name.string_len; i += 2) {
                    char32_t unit = static_cast<char32_t>((name.string[i] << 8) | name.string[i + 1]);
                    if (unit >= 0xD800 && unit <= 0xDBFF && i + 3 < name.string_len) {
                        const auto low = static_cast<char32_t>((name.string[i + 2] << 8) | name.string[i + 3]);
                        if (low >= 0xDC00 && low <= 0xDFFF) {
                            unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
                            i += 2;
                        }
                    }
                    appendUtf8(out, unit);
                }
                return out;
            }
            if (name.platform_id == TT_PLATFORM_MACINTOSH && name.encoding_id == TT_MAC_ID_ROMAN) {
                for (FT_UInt i = 0; i < name.string_len; ++i) {
                    if (name.string[i] >= 0x80) {
                        return std::nullopt;
                    }
                    out.push_back(static_cast<char>(name.string[i]));
                }
                return out;
            }
            return std::nullopt;
        }

        /// Whether `name` is the face's family name, typographic family name or
        /// full name, ignoring ASCII case.
        bool hasName(FT_Face face, std::string_view name) {
            if (face->family_name && equalsIgnoringAsciiCase(face->family_name, name)) {
                return true;
            }
            if (!FT_IS_SFNT(face)) {
                return false;
            }
            const FT_UInt count = FT_Get_Sfnt_Name_Count(face);
            for (FT_UInt i = 0; i < count; ++i) {
                FT_SfntName record;
                if (FT_Get_Sfnt_Name(face, i, &record) != 0) {
                    continue;
                }
                if (record.name_id != TT_NAME_ID_FONT_FAMILY && record.name_id != TT_NAME_ID_FULL_NAME && record.name_id != TT_NAME_ID_TYPOGRAPHIC_FAMILY) {
                    continue;
                }
                if (const auto text = decodeName(record); text && equalsIgnoringAsciiCase(*text, name)) {
                    return true;
                }
            }
            return false;
        }

        /// How far a face's style is from the one asked for; a slant mismatch
        /// counts for more than a weight mismatch, as in Fontconfig.
        int styleDistance(FT_Face face, bool bold, bool italic) {
            const bool faceBold = (face->style_flags & FT_STYLE_FLAG_BOLD) != 0;
            const bool faceItalic = (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
            return (faceBold != bold ? 1 : 0) + (faceItalic != italic ? 2 : 0);
        }

        struct Candidate {
            FaceLocation location;
            int distance = 0;
        };

        /// Considers each outline face in `file` named `name`, keeping in `best`
        /// the closest to the style asked for (the first of equally close ones).
        void considerFile(FT_Library library, const fs::path& file, std::string_view name, bool bold, bool italic, std::optional<Candidate>& best) {
            FT_Long count = 1;
            for (FT_Long index = 0; index < count; ++index) {
                const auto face = openFace(library, {file, index, {}});
                if (!face) {
                    return;
                }
                count = face->num_faces;
                if (!FT_IS_SCALABLE(face.get()) || !hasName(face.get(), name)) {
                    continue;
                }
                const int distance = styleDistance(face.get(), bold, italic);
                if (!best || distance < best->distance) {
                    best = Candidate{{file, index, {}}, distance};
                }
            }
        }

        bool hasFontExtension(const fs::path& file) {
            static constexpr std::string_view extensions[] = {".ttf", ".otf", ".ttc", ".otc", ".pfa", ".pfb", ".woff", ".woff2", ".dfont"};
            const auto extension = file.extension().string();
            return std::ranges::any_of(extensions, [&](std::string_view known) { return equalsIgnoringAsciiCase(extension, known); });
        }

        /// The closest face named `name` in `path`: a font file, or the font
        /// files in a directory and its subdirectories, taken in path order.
        std::optional<FaceLocation> findInPath(FT_Library library, const fs::path& path, std::string_view name, bool bold, bool italic) {
            std::optional<Candidate> best;
            std::error_code ec;
            if (fs::is_directory(path, ec)) {
                std::vector<fs::path> files;
                for (fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
                    std::error_code fileError;
                    if (it->is_regular_file(fileError) && hasFontExtension(it->path())) {
                        files.push_back(it->path());
                    }
                }
                std::ranges::sort(files);
                for (const auto& file : files) {
                    considerFile(library, file, name, bold, italic, best);
                }
            } else if (fs::is_regular_file(path, ec)) {
                considerFile(library, path, name, bold, italic, best);
            }
            if (!best) {
                return std::nullopt;
            }
            return best->location;
        }

        /// The installed face Fontconfig picks for `name`, unless it would
        /// substitute another family.
        std::optional<FaceLocation> matchOnSystem(std::string_view name, bool bold, bool italic) {
            static const bool initialized = FcInit() == FcTrue;
            if (!initialized) {
                return std::nullopt;
            }
            const std::string family(name);
            const PatternPtr pattern(FcPatternCreate());
            if (!pattern) {
                return std::nullopt;
            }
            FcPatternAddString(pattern.get(), FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
            FcPatternAddInteger(pattern.get(), FC_WEIGHT, bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
            FcPatternAddInteger(pattern.get(), FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
            FcConfigSubstitute(nullptr, pattern.get(), FcMatchPattern);
            FcDefaultSubstitute(pattern.get());
            FcResult result = FcResultNoMatch;
            const PatternPtr match(FcFontMatch(nullptr, pattern.get(), &result));
            if (!match || result != FcResultMatch) {
                return std::nullopt;
            }
            bool named = false;
            FcChar8* matchedFamily = nullptr;
            for (int i = 0; !named && FcPatternGetString(match.get(), FC_FAMILY, i, &matchedFamily) == FcResultMatch; ++i) {
                named = equalsIgnoringAsciiCase(reinterpret_cast<const char*>(matchedFamily), name);
            }
            FcChar8* matchedFullName = nullptr;
            for (int i = 0; !named && FcPatternGetString(match.get(), FC_FULLNAME, i, &matchedFullName) == FcResultMatch; ++i) {
                named = equalsIgnoringAsciiCase(reinterpret_cast<const char*>(matchedFullName), name);
            }
            FcChar8* file = nullptr;
            if (!named || FcPatternGetString(match.get(), FC_FILE, 0, &file) != FcResultMatch) {
                return std::nullopt;
            }
            int index = 0;
            FcPatternGetInteger(match.get(), FC_INDEX, 0, &index);
            return FaceLocation{detail::fromUtf8(reinterpret_cast<const char*>(file)), index, {}};
        }

        /// matchOnSystem(), each name and style matched once: Fontconfig's
        /// match costs far more than drawing most text set in it.
        std::optional<FaceLocation> findOnSystem(std::string_view name, bool bold, bool italic) {
            static std::mutex mutex;
            static std::map<std::tuple<std::string, bool, bool>, std::optional<FaceLocation>> found;
            const std::scoped_lock lock(mutex);
            auto key = std::tuple(std::string(name), bold, italic);
            if (const auto at = found.find(key); at != found.end()) {
                return at->second;
            }
            return found.emplace(std::move(key), matchOnSystem(name, bold, italic)).first->second;
        }

        /// The code point that starts at byte `offset` of valid UTF-8 `text`.
        char32_t codePointAt(std::string_view text, std::size_t offset) {
            const auto byte = [&](std::size_t i) {
                return static_cast<char32_t>(static_cast<unsigned char>(text[i]));
            };
            const char32_t lead = byte(offset);
            if (lead < 0x80) {
                return lead;
            }
            const std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
            char32_t cp = lead & (0x7F >> length);
            for (std::size_t i = 1; i < length; ++i) {
                cp = (cp << 6) | (byte(offset + i) & 0x3F);
            }
            return cp;
        }

        /// The points of a glyph outline's contours as FT_Outline_Decompose
        /// walks them, with each curve replaced by straight segments that
        /// stray from it by at most `tolerance` (all in font units).
        struct Flattener {
            double tolerance = 0.0;
            geo::Vector<2, double> offset;
            std::vector<geo::Polygon2d>* contours = nullptr;
            geo::Vector<2, double> current;
            double scale = 1.0;  ///< From the face's units to the ones wanted.

            static Flattener& from(void* user) { return *static_cast<Flattener*>(user); }

            geo::Vector<2, double> point(const FT_Vector* v) const {
                return {static_cast<double>(v->x) * scale + offset.x(), static_cast<double>(v->y) * scale + offset.y()};
            }

            void add(const geo::Vector<2, double>& p) {
                contours->back().points.push_back(p);
                current = p;
            }

            /// Adds the points that follow the curve `at` (with first and second
            /// derivatives `velocity` and `acceleration`) from t = 0 to 1, each
            /// step as long as the tolerance allows.
            ///
            /// Each step is first sized from the curvature where it starts: a
            /// chord over a parameter step h strays from the curve by about h²/8
            /// times the part of the second derivative across the curve,
            /// |B' × B''| / |B'|.  The step is then checked against the chord it
            /// would make: across that chord the curve's offset is a function
            /// that is zero at both ends, so it strays by at most h²/8 times the
            /// largest part of B'' across the chord, which (for curves of degree
            /// at most three, whose B'' is linear) is at one end of the step.
            /// Steps that fail are shortened to fit that bound and checked again.
            template <class At, class Velocity, class Acceleration>
            void flatten(At at, Velocity velocity, Acceleration acceleration) {
                // No curve is cut into more than this many steps.
                constexpr double shortest = 1.0 / 1024.0;
                const auto across = [](const geo::Vector<2, double>& direction, const geo::Vector<2, double>& v) {
                    return std::abs(direction.x() * v.y() - direction.y() * v.x());
                };
                double t = 0.0;
                geo::Vector<2, double> start = at(0.0);
                while (t < 1.0) {
                    const auto tangent = velocity(t);
                    const double speed = tangent.magnitude();
                    const double bend = speed > 0.0 ? across(tangent, acceleration(t)) / speed : 0.0;
                    double h = bend > 0.0 ? std::sqrt(8.0 * tolerance / bend) : 1.0;
                    while (true) {
                        h = std::clamp(h, shortest, 1.0 - t);
                        const auto end = at(t + h);
                        const double chord = (end - start).magnitude();
                        if (h <= shortest || chord == 0.0) {
                            break;
                        }
                        const auto direction = (end - start) * (1.0 / chord);
                        const double most = std::max(across(direction, acceleration(t)), across(direction, acceleration(t + h)));
                        if (most * h * h <= 8.0 * tolerance) {
                            break;
                        }
                        // Shrink to fit the bound, and at least by a little so the loop ends.
                        h = std::min(std::sqrt(8.0 * tolerance / most), h * 0.9);
                    }
                    t = t + h >= 1.0 ? 1.0 : t + h;
                    start = at(t);
                    add(start);
                }
            }

            static int moveTo(const FT_Vector* to, void* user) {
                auto& self = from(user);
                self.contours->emplace_back();
                self.add(self.point(to));
                return 0;
            }

            static int lineTo(const FT_Vector* to, void* user) {
                auto& self = from(user);
                self.add(self.point(to));
                return 0;
            }

            static int conicTo(const FT_Vector* control, const FT_Vector* to, void* user) {
                auto& self = from(user);
                const auto p0 = self.current;
                const auto p1 = self.point(control);
                const auto p2 = self.point(to);
                const auto second = (p0 - p1 * 2.0 + p2) * 2.0;
                self.flatten([&](double t) { return p0 * ((1 - t) * (1 - t)) + p1 * (2.0 * (1 - t) * t) + p2 * (t * t); },
                             [&](double t) { return (p1 - p0) * (2.0 * (1 - t)) + (p2 - p1) * (2.0 * t); }, [&](double) { return second; });
                return 0;
            }

            static int cubicTo(const FT_Vector* control1, const FT_Vector* control2, const FT_Vector* to, void* user) {
                auto& self = from(user);
                const auto p0 = self.current;
                const auto p1 = self.point(control1);
                const auto p2 = self.point(control2);
                const auto p3 = self.point(to);
                self.flatten(
                    [&](double t) {
                        const double u = 1 - t;
                        return p0 * (u * u * u) + p1 * (3.0 * u * u * t) + p2 * (3.0 * u * t * t) + p3 * (t * t * t);
                    },
                    [&](double t) {
                        const double u = 1 - t;
                        return (p1 - p0) * (3.0 * u * u) + (p2 - p1) * (6.0 * u * t) + (p3 - p2) * (3.0 * t * t);
                    },
                    [&](double t) { return (p0 - p1 * 2.0 + p2) * (6.0 * (1 - t)) + (p1 - p2 * 2.0 + p3) * (6.0 * t); });
                return 0;
            }
        };

        /// Appends the outline of glyph `glyph` of `face`, its origin at
        /// `origin`, to `contours`, in font units (scaled by `scale`) with y up.  Each contour's
        /// points turn as TrueType's outer contours do (clockwise with y up)
        /// when it is filled, and the other way when it is a hole.
        Result<void> appendOutline(FT_Face face, FT_UInt glyph, const geo::Vector<2, double>& origin, double tolerance,
                                   std::vector<geo::Polygon2d>& contours, double scale = 1.0) {
            if (FT_Load_Glyph(face, glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0 || face->glyph->format != FT_GLYPH_FORMAT_OUTLINE) {
                return failure(ErrorCode::RenderingFailed, "glyph " + std::to_string(glyph) + " has no outline");
            }
            FT_Outline& outline = face->glyph->outline;
            static const FT_Outline_Funcs funcs = {&Flattener::moveTo, &Flattener::lineTo, &Flattener::conicTo, &Flattener::cubicTo, 0, 0};
            const std::size_t first = contours.size();
            Flattener flattener{tolerance, origin, &contours, {}, scale};
            if (FT_Outline_Decompose(&outline, &funcs, &flattener) != 0) {
                return failure(ErrorCode::RenderingFailed, "glyph " + std::to_string(glyph) + " has a malformed outline");
            }
            const bool reverse = FT_Outline_Get_Orientation(&outline) == FT_ORIENTATION_POSTSCRIPT;
            for (std::size_t i = first; i < contours.size(); ++i) {
                auto& points = contours[i].points;
                // The walk ends back where the contour started.
                if (points.size() > 1 && points.back() == points.front()) {
                    points.pop_back();
                }
                if (reverse) {
                    std::ranges::reverse(points);
                }
            }
            std::erase_if(contours, [&](const geo::Polygon2d& contour) { return contour.points.size() < 3; });
            return {};
        }

        /// The edges of a glyph outline's contours as FT_Outline_Decompose
        /// walks them, each quadratic curve raised to the cubic it is (all in
        /// font units).
        struct Tracer {
            geo::Vector<2, double> offset;
            std::vector<geo::BRep2d::Loop>* loops = nullptr;
            geo::Vector<2, double> current;
            double scale = 1.0;  ///< From the face's units to the ones wanted.

            static Tracer& from(void* user) { return *static_cast<Tracer*>(user); }

            geo::Vector<2, double> point(const FT_Vector* v) const {
                return {static_cast<double>(v->x) * scale + offset.x(), static_cast<double>(v->y) * scale + offset.y()};
            }

            static int moveTo(const FT_Vector* to, void* user) {
                auto& self = from(user);
                self.loops->emplace_back();
                self.current = self.point(to);
                return 0;
            }

            static int lineTo(const FT_Vector* to, void* user) {
                auto& self = from(user);
                const auto p = self.point(to);
                // The walk closes each contour with a line, of no length when
                // it already ends where it started.
                if (p != self.current) {
                    self.loops->back().edges.emplace_back(geo::Line2d{self.current, p});
                    self.current = p;
                }
                return 0;
            }

            static int conicTo(const FT_Vector* control, const FT_Vector* to, void* user) {
                auto& self = from(user);
                const auto p1 = self.point(control);
                const auto p2 = self.point(to);
                const auto& p0 = self.current;
                self.loops->back().edges.emplace_back(geo::Bezier2d{p0, p0 + (p1 - p0) * (2.0 / 3.0), p2 + (p1 - p2) * (2.0 / 3.0), p2});
                self.current = p2;
                return 0;
            }

            static int cubicTo(const FT_Vector* control1, const FT_Vector* control2, const FT_Vector* to, void* user) {
                auto& self = from(user);
                const auto p3 = self.point(to);
                self.loops->back().edges.emplace_back(geo::Bezier2d{self.current, self.point(control1), self.point(control2), p3});
                self.current = p3;
                return 0;
            }
        };

        /// Appends the outline of glyph `glyph` of `face`, its origin at
        /// `origin`, to `loops`, as appendOutline appends it to contours but
        /// with its curves kept.
        Result<void> appendLoops(FT_Face face, FT_UInt glyph, const geo::Vector<2, double>& origin, std::vector<geo::BRep2d::Loop>& loops,
                                 double scale = 1.0) {
            if (FT_Load_Glyph(face, glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0 || face->glyph->format != FT_GLYPH_FORMAT_OUTLINE) {
                return failure(ErrorCode::RenderingFailed, "glyph " + std::to_string(glyph) + " has no outline");
            }
            FT_Outline& outline = face->glyph->outline;
            static const FT_Outline_Funcs funcs = {&Tracer::moveTo, &Tracer::lineTo, &Tracer::conicTo, &Tracer::cubicTo, 0, 0};
            const std::size_t first = loops.size();
            Tracer tracer{origin, &loops, {}, scale};
            if (FT_Outline_Decompose(&outline, &funcs, &tracer) != 0) {
                return failure(ErrorCode::RenderingFailed, "glyph " + std::to_string(glyph) + " has a malformed outline");
            }
            if (FT_Outline_Get_Orientation(&outline) == FT_ORIENTATION_POSTSCRIPT) {
                for (std::size_t i = first; i < loops.size(); ++i) {
                    reverseLoop(loops[i]);
                }
            }
            std::erase_if(loops, [](const geo::BRep2d::Loop& loop) { return loop.edges.empty(); });
            return {};
        }

        /// A glyph's centre lines, less any edge drawn already (as a stroke
        /// out and back along itself draws each), which stroking would only
        /// draw again.
        std::vector<geo::BRep2d::Loop> drawnCentreLines(const detail::svg::CentreLines& strokes) {
            std::vector<geo::BRep2d::Loop> out;
            std::vector<geo::BRep2d::Edge> drawn;
            for (const auto& path : strokes.paths) {
                geo::BRep2d::Loop& kept = out.emplace_back();
                for (const auto& edge : path.edges) {
                    if (std::ranges::find(drawn, edge) != drawn.end() || std::ranges::find(drawn, geo::BRep2d::reversed(edge)) != drawn.end()) {
                        continue;
                    }
                    drawn.push_back(edge);
                    kept.edges.push_back(edge);
                }
                if (kept.edges.empty()) {
                    out.pop_back();
                }
            }
            return out;
        }

        /// The installed face Fontconfig picks, in the style asked for, for
        /// code point `cp`, if it has a glyph for it.
        std::optional<FaceLocation> findCoveringOnSystem(char32_t cp, bool bold, bool italic) {
            static const bool initialized = FcInit() == FcTrue;
            if (!initialized) {
                return std::nullopt;
            }
            const PatternPtr pattern(FcPatternCreate());
            FcCharSet* charSet = FcCharSetCreate();
            if (!pattern || !charSet) {
                if (charSet) {
                    FcCharSetDestroy(charSet);
                }
                return std::nullopt;
            }
            FcCharSetAddChar(charSet, static_cast<FcChar32>(cp));
            FcPatternAddCharSet(pattern.get(), FC_CHARSET, charSet);
            FcCharSetDestroy(charSet);
            FcPatternAddBool(pattern.get(), FC_SCALABLE, FcTrue);
            FcPatternAddInteger(pattern.get(), FC_WEIGHT, bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
            FcPatternAddInteger(pattern.get(), FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
            FcConfigSubstitute(nullptr, pattern.get(), FcMatchPattern);
            FcDefaultSubstitute(pattern.get());
            FcResult result = FcResultNoMatch;
            const PatternPtr match(FcFontMatch(nullptr, pattern.get(), &result));
            FcChar8* file = nullptr;
            if (!match || result != FcResultMatch || FcPatternGetString(match.get(), FC_FILE, 0, &file) != FcResultMatch) {
                return std::nullopt;
            }
            int index = 0;
            FcPatternGetInteger(match.get(), FC_INDEX, 0, &index);
            return FaceLocation{detail::fromUtf8(reinterpret_cast<const char*>(file)), index, {}};
        }

        /// Where layOut looks for glyphs the face it lays text out in lacks:
        /// the default font, unless that is the face, then (when system fonts
        /// may be used) the installed face Fontconfig picks for the character.
        /// What none of them has is drawn as the face's missing-glyph glyph.
        struct Fallbacks {
            bool useSystemFonts = false;
            bool bold = false;
            bool italic = false;
        };

        /// A face opened for shaping, with the scale from its units to those
        /// of the face text is laid out in, and its SVG table when centre
        /// lines are wanted from it.
        struct ShapingFace {
            FacePtr face;
            HarfBuzzFontPtr font;
            std::vector<unsigned char> svgTable;
            double scale = 1.0;
        };

        Result<ShapingFace> openShapingFace(FT_Library library, const FaceLocation& location, bool loadSvg) {
            ShapingFace out;
            out.face = openFace(library, location);
            if (!out.face) {
                return failure(ErrorCode::RenderingFailed,
                               detail::quoted(location.file) + ": cannot be read as a font (face " + std::to_string(location.index) + ")");
            }
            FT_Face face = out.face.get();
            if (!FT_IS_SCALABLE(face) || face->units_per_EM == 0) {
                return failure(ErrorCode::RenderingFailed, detail::quoted(location.file) + ": not an outline font");
            }
            // One pixel per font unit, so HarfBuzz positions are font units in 26.6.
            if (FT_Set_Char_Size(face, 0, static_cast<FT_F26Dot6>(face->units_per_EM) * 64, 72, 72) != 0) {
                return failure(ErrorCode::RenderingFailed, detail::quoted(location.file) + ": cannot be scaled");
            }
            out.font.reset(hb_ft_font_create_referenced(face));
            hb_ft_font_set_load_flags(out.font.get(), FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP);
            if (loadSvg) {
                const FT_ULong tag = FT_MAKE_TAG('S', 'V', 'G', ' ');
                FT_ULong length = 0;
                if (FT_Load_Sfnt_Table(face, tag, 0, nullptr, &length) == 0 && length > 0) {
                    out.svgTable.resize(length);
                    if (FT_Load_Sfnt_Table(face, tag, 0, out.svgTable.data(), &length) != 0) {
                        out.svgTable.clear();
                    }
                }
            }
            return out;
        }

        /// `line` from byte `start` for `length` bytes shaped in `face`, the
        /// rest of the line given as context; false when a buffer cannot be
        /// had.
        bool shape(hb_buffer_t* buffer, hb_font_t* font, std::string_view line, std::size_t start, std::size_t length) {
            hb_buffer_clear_contents(buffer);
            hb_buffer_add_utf8(buffer, line.data(), static_cast<int>(line.size()), static_cast<unsigned>(start), static_cast<int>(length));
            hb_buffer_guess_segment_properties(buffer);
            hb_shape(font, buffer, nullptr, 0);
            return hb_buffer_allocation_successful(buffer);
        }

        Result<Layout> layOut(FT_Library library, const FaceLocation& location, std::string_view faceName, std::string_view text, Outlines outlines = {},
                              Fallbacks fallbacks = {}) {
            const bool wantSvg = outlines.centreLines && outlines.kind != Outlines::Kind::None;
            auto opened = openShapingFace(library, location, wantSvg);
            if (!opened) {
                return std::unexpected(opened.error());
            }
            ShapingFace primary = std::move(*opened);
            FT_Face face = primary.face.get();
            const BufferPtr buffer(hb_buffer_create());
            const BufferPtr fallbackBuffer(hb_buffer_create());
            if (!hb_buffer_allocation_successful(buffer.get()) || !hb_buffer_allocation_successful(fallbackBuffer.get())) {
                return failure(ErrorCode::RenderingFailed, "cannot allocate a text buffer");
            }

            Layout layout;
            layout.ascender = static_cast<double>(face->ascender);
            layout.descender = static_cast<double>(face->descender);
            layout.lineHeight = static_cast<double>(face->height);
            layout.unitsPerEm = static_cast<double>(face->units_per_EM);

            // Fallback faces, opened when first needed and kept by file and
            // index; a face that cannot be opened is kept as null.
            std::vector<std::pair<FaceLocation, std::unique_ptr<ShapingFace>>> fallbackFaces;
            const auto fallbackFace = [&](const FaceLocation& at) -> ShapingFace* {
                for (auto& [known, kept] : fallbackFaces) {
                    if (known.file == at.file && known.index == at.index && known.memory.data() == at.memory.data()) {
                        return kept.get();
                    }
                }
                auto shaping = openShapingFace(library, at, wantSvg);
                std::unique_ptr<ShapingFace> kept;
                if (shaping) {
                    kept = std::make_unique<ShapingFace>(std::move(*shaping));
                    kept->scale = layout.unitsPerEm / static_cast<double>(kept->face->units_per_EM);
                }
                return fallbackFaces.emplace_back(at, std::move(kept)).second.get();
            };
            const bool primaryIsDefault = location.memory.data() == detail::defaultFont;

            std::size_t start = 0;
            while (true) {
                const std::size_t newline = text.find('\n', start);
                std::string_view line = text.substr(start, newline == std::string_view::npos ? text.npos : newline - start);
                if (line.ends_with('\r')) {
                    line.remove_suffix(1);
                }
                LaidOutLine& laidOut = layout.lines.emplace_back();

                if (!shape(buffer.get(), primary.font.get(), line, 0, line.size())) {
                    return failure(ErrorCode::RenderingFailed, "cannot allocate a text buffer");
                }
                unsigned int count = 0;
                const hb_glyph_info_t* glyphs = hb_buffer_get_glyph_infos(buffer.get(), &count);
                const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buffer.get(), &count);
                double advance = 0.0;  // In the face's units, 26.6.

                // Adds glyph `glyph` of `from` at the pen, offset by `position`.
                const auto place = [&](const ShapingFace& from, hb_codepoint_t glyph, const hb_glyph_position_t& position) -> Result<void> {
                    const geo::Vector<2, double> origin{(advance + position.x_offset * from.scale) / 64.0, position.y_offset * from.scale / 64.0};
                    advance += position.x_advance * from.scale;
                    std::optional<detail::svg::CentreLines> strokes;
                    if (!from.svgTable.empty()) {
                        strokes = detail::svg::centreLines(from.svgTable, glyph);
                    }
                    if (strokes) {
                        if (from.scale != 1.0) {
                            const auto matrix = geo::scaleMatrix(Vector2d{from.scale, from.scale});
                            for (auto& path : strokes->paths) {
                                for (auto& edge : path.edges) {
                                    edge = std::visit([&](const auto& e) -> geo::BRep2d::Edge { return e.transformed(matrix); }, edge);
                                }
                            }
                        }
                        laidOut.strokedGlyphs.push_back({origin, drawnCentreLines(*strokes)});
                        if (&from == &primary || layout.strokeWidth == 0.0) {
                            layout.strokeWidth = strokes->width * from.scale;
                        }
                    } else if (outlines.kind != Outlines::Kind::None) {
                        FT_Face ftFace = from.face.get();
                        const auto added = outlines.kind == Outlines::Kind::Curves
                                               ? appendLoops(ftFace, glyph, origin, laidOut.loops, from.scale)
                                               : appendOutline(ftFace, glyph, origin, outlines.tolerance * layout.unitsPerEm, laidOut.contours, from.scale);
                        // The missing-glyph glyph may well be blank.
                        if (!added && glyph != 0) {
                            return failure(added.error().code, detail::quotedName(faceName) + ": " + added.error().message);
                        }
                    }
                    return {};
                };

                for (unsigned int i = 0; i < count;) {
                    if (glyphs[i].codepoint != 0) {
                        if (auto placed = place(primary, glyphs[i].codepoint, positions[i]); !placed) {
                            return std::unexpected(placed.error());
                        }
                        ++i;
                        continue;
                    }
                    // A run of glyphs the face lacks, and the bytes of the
                    // line its clusters cover (whichever way the text runs).
                    unsigned int end = i;
                    std::uint32_t first = glyphs[i].cluster;
                    std::uint32_t last = glyphs[i].cluster;
                    while (end < count && glyphs[end].codepoint == 0) {
                        first = std::min(first, glyphs[end].cluster);
                        last = std::max(last, glyphs[end].cluster);
                        ++end;
                    }
                    std::size_t runEnd = line.size();
                    for (unsigned int j = 0; j < count; ++j) {
                        if (glyphs[j].cluster > last) {
                            runEnd = std::min<std::size_t>(runEnd, glyphs[j].cluster);
                        }
                    }

                    std::vector<FaceLocation> candidates;
                    if (!primaryIsDefault) {
                        candidates.push_back({{}, 0, {detail::defaultFont, detail::defaultFontSize}});
                    }
                    if (fallbacks.useSystemFonts) {
                        if (auto covering = findCoveringOnSystem(codePointAt(line, first), fallbacks.bold, fallbacks.italic)) {
                            candidates.push_back(std::move(*covering));
                        }
                    }
                    bool placedRun = false;
                    for (const FaceLocation& candidate : candidates) {
                        ShapingFace* fallback = fallbackFace(candidate);
                        if (!fallback || !shape(fallbackBuffer.get(), fallback->font.get(), line, first, runEnd - first)) {
                            continue;
                        }
                        unsigned int fallbackCount = 0;
                        const hb_glyph_info_t* fallbackGlyphs = hb_buffer_get_glyph_infos(fallbackBuffer.get(), &fallbackCount);
                        const hb_glyph_position_t* fallbackPositions = hb_buffer_get_glyph_positions(fallbackBuffer.get(), &fallbackCount);
                        if (fallbackCount == 0 ||
                            std::any_of(fallbackGlyphs, fallbackGlyphs + fallbackCount, [](const hb_glyph_info_t& glyph) { return glyph.codepoint == 0; })) {
                            continue;
                        }
                        for (unsigned int j = 0; j < fallbackCount; ++j) {
                            if (auto placed = place(*fallback, fallbackGlyphs[j].codepoint, fallbackPositions[j]); !placed) {
                                return std::unexpected(placed.error());
                            }
                        }
                        placedRun = true;
                        break;
                    }
                    if (!placedRun) {
                        for (unsigned int j = i; j < end; ++j) {
                            if (auto placed = place(primary, 0, positions[j]); !placed) {
                                return std::unexpected(placed.error());
                            }
                        }
                    }
                    i = end;
                }
                laidOut.width = std::abs(advance) / 64.0;
                layout.width = std::max(layout.width, laidOut.width);

                if (newline == std::string_view::npos) {
                    break;
                }
                start = newline + 1;
            }
            return layout;
        }

#endif

        /// `text` laid out in `font`'s outline face (found as
        /// Font::measureText describes), with the scale from font units to
        /// millimetres on each axis and the distance between baselines in font
        /// units, with the glyph outlines `outlines` asks for.
        struct ScaledLayout {
            Layout layout;
            double scaleX = 0.0;
            double scaleY = 0.0;
            double pitch = 0.0;

            /// The size of the text, in millimetres.
            [[nodiscard]] Vector2d size() const {
                const double lastBaseline = pitch * static_cast<double>(layout.lines.size() - 1);
                return {layout.width * scaleX, (layout.ascender + lastBaseline - layout.descender) * scaleY};
            }
        };

        Result<ScaledLayout> layOutInFont(const Font& font, const std::string& text, const std::vector<fs::path>& fontPaths, bool useSystemFonts,
                                          Outlines outlines) {
            const auto positive = [](const std::optional<double>& value) {
                return value && std::isfinite(*value) && *value > 0.0;
            };
            if ((font.height && !positive(font.height)) || (font.width && !positive(font.width)) || (!font.height && !font.width)) {
                return failure(ErrorCode::InvalidArgument, "the font size must be positive to measure text");
            }
            if (!detail::isValidUtf8(text)) {
                return failure(ErrorCode::InvalidEncoding, "the text to measure is not valid UTF-8");
            }
#if KICAD_RW_WITH_FONTS
            FT_Library rawLibrary = nullptr;
            if (FT_Init_FreeType(&rawLibrary) != 0) {
                return failure(ErrorCode::RenderingFailed, "FreeType could not be initialized");
            }
            const LibraryPtr library(rawLibrary);

            const FaceRequest request = faceRequest(font.face);
            outlines.centreLines = request.fallBackToDefault;
            std::string name = request.name;
            const bool wantBold = font.bold.value_or(false);
            const bool wantItalic = font.italic.value_or(false);
            std::optional<FaceLocation> location;
            for (const auto& path : name == defaultFontName ? std::vector<fs::path>{} : fontPaths) {
                if ((location = findInPath(library.get(), path, name, wantBold, wantItalic))) {
                    break;
                }
            }
            if (!location && useSystemFonts && name != defaultFontName) {
                location = findOnSystem(name, wantBold, wantItalic);
            }
            if (!location && request.fallBackToDefault) {
                name = std::string(defaultFontName);
                location = FaceLocation{{}, 0, {detail::defaultFont, detail::defaultFontSize}};
            }
            if (!location) {
                return failure(ErrorCode::FontNotFound, "no font named " + detail::quotedName(name) + " was found" +
                                                            (fontPaths.empty() ? "" : " in the font paths") +
                                                            (useSystemFonts ? (fontPaths.empty() ? " on the system" : " or on the system") : ""));
            }

            const double emHeight = font.height.value_or(font.width.value_or(0.0));
            const double emWidth = font.width.value_or(emHeight);
            auto layout = layOut(library.get(), *location, name, text, outlines, {useSystemFonts, wantBold, wantItalic});
            if (!layout) {
                return std::unexpected(layout.error());
            }
            ScaledLayout out{std::move(*layout), 0.0, 0.0, 0.0};
            out.scaleX = emWidth / out.layout.unitsPerEm;
            out.scaleY = emHeight / out.layout.unitsPerEm;
            out.pitch = out.layout.lineHeight * font.lineSpacing.value_or(1.0);
            return out;
#else
            (void)fontPaths;
            (void)useSystemFonts;
            (void)outlines;
            return failure(ErrorCode::RenderingFailed, "this build of kicad_rw has no font support");
#endif
        }

        /// Where text of `size` sits in its own frame, by `text`'s
        /// justification (see Text::measure): the top left of its box before
        /// mirroring and turning, and the matrix that mirrors and turns it.
        struct Frame {
            Vector2d topLeft;
            Matrix3x3d matrix;
        };

        Frame frameOf(const Text& text, const Vector2d& size) {
            const Justification justify = text.justification.value_or(Justification{});
            double left = -size.x() / 2.0;
            if (justify.horizontal == HorizontalJustification::Left) {
                left = 0.0;
            } else if (justify.horizontal == HorizontalJustification::Right) {
                left = -size.x();
            }
            double top = -size.y() / 2.0;
            if (justify.vertical == VerticalJustification::Top) {
                top = 0.0;
            } else if (justify.vertical == VerticalJustification::Bottom) {
                top = -size.y();
            }
            Matrix3x3d matrix = Matrix3x3d::identity();
            if (justify.mirror) {
                matrix = geo::scaleMatrix(Vector2d{-1.0, 1.0});
            }
            return {{left, top}, matrix};
        }

        /// The matrix that places line `index` of `laidOut`, in font units
        /// with y up, in `text`'s own frame, and whether it
        /// keeps the way contours turn (so that they must be reversed to
        /// keep filled ones turning clockwise as displayed).
        struct LinePlacement {
            Matrix3x3d matrix;
            bool reverse = false;
        };

        LinePlacement placeLine(const Text& text, const ScaledLayout& laidOut, std::size_t index) {
            const Vector2d size = laidOut.size();
            const Frame frame = frameOf(text, size);
            const Justification justify = text.justification.value_or(Justification{});
            const double width = laidOut.layout.lines[index].width * laidOut.scaleX;
            double indent = (size.x() - width) / 2.0;
            if (justify.horizontal == HorizontalJustification::Left) {
                indent = 0.0;
            } else if (justify.horizontal == HorizontalJustification::Right) {
                indent = size.x() - width;
            }
            const double baseline = (laidOut.layout.ascender + laidOut.pitch * static_cast<double>(index)) * laidOut.scaleY;
            // Font units have y up; the text's frame has it down.
            const Matrix3x3d matrix = frame.matrix * geo::translationMatrix(frame.topLeft + Vector2d{indent, baseline}) *
                                      geo::scaleMatrix(Vector2d{laidOut.scaleX, -laidOut.scaleY});
            // Outer contours turn clockwise with y up; keep them turning
            // clockwise as displayed (a positive signedArea) once placed.
            return {matrix, matrix.determinant() > 0.0};
        }

        /// Glyphs' strokes as strokedGlyph() works them out, kept by what they
        /// are worked out from, so that a glyph is stroked once for each
        /// size, width, mirroring and thickness it is drawn at, however often
        /// it is drawn.  Text may be drawn on several threads at once, so a
        /// lock guards them, and a stroke being drawn is kept alive should
        /// they be cleared meanwhile.
        struct GlyphStrokes {
            std::mutex mutex;
            std::unordered_map<std::string, std::shared_ptr<const geo::BRep2d>> shapes;
        };

        /// How many glyphs' strokes are kept, at a few kilobytes each: past
        /// that they are all forgotten and worked out again as they are
        /// drawn.
        constexpr std::size_t keptGlyphStrokes = 4096;

        GlyphStrokes& glyphStrokes() {
            static GlyphStrokes strokes;
            return strokes;
        }

        /// The centre lines `centreLines`, moved by `linear`, stroked with
        /// round ends and joins `width` wide.
        std::shared_ptr<const geo::BRep2d> strokedGlyph(const std::vector<geo::BRep2d::Loop>& centreLines, const Matrix3x3d& linear, double width) {
            // Every number the strokes are worked out from, as stored, so
            // that only the same numbers find the same strokes.  Centre
            // lines are lines and Béziers; any other edge isn't kept.
            std::string key;
            bool keep = true;
            const auto add = [&](double value) {
                const auto bytes = std::bit_cast<std::array<char, sizeof value>>(value);
                key.append(bytes.data(), bytes.size());
            };
            const auto addPoint = [&](const Vector2d& point) {
                add(point.x());
                add(point.y());
            };
            add(width);
            for (std::size_t x = 0; x < 2; ++x) {
                for (std::size_t y = 0; y < 2; ++y) {
                    add(linear[x, y]);
                }
            }
            geo::BRep2d lines;
            for (const auto& loop : centreLines) {
                key.push_back('(');
                auto& placed = lines.loops.emplace_back();
                for (const auto& edge : loop.edges) {
                    if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                        key.push_back('l');
                        addPoint(line->start);
                        addPoint(line->end);
                    } else if (const auto* curve = std::get_if<geo::Bezier2d>(&edge)) {
                        key.push_back('b');
                        for (const Vector2d& point : {curve->start, curve->control1, curve->control2, curve->end}) {
                            addPoint(point);
                        }
                    } else {
                        keep = false;
                    }
                    placed.edges.push_back(std::visit([&](const auto& e) -> geo::BRep2d::Edge { return e.transformed(linear); }, edge));
                }
            }

            GlyphStrokes& strokes = glyphStrokes();
            if (keep) {
                const std::scoped_lock lock(strokes.mutex);
                if (const auto found = strokes.shapes.find(key); found != strokes.shapes.end()) {
                    return found->second;
                }
            }
            auto shape = std::make_shared<const geo::BRep2d>(lines.stroked(width));
            if (keep) {
                const std::scoped_lock lock(strokes.mutex);
                if (strokes.shapes.size() >= keptGlyphStrokes) {
                    strokes.shapes.clear();
                }
                strokes.shapes.emplace(std::move(key), shape);
            }
            return shape;
        }

        /// `edge` moved by `offset`, a circular arc staying circular.
        geo::BRep2d::Edge moved(const geo::BRep2d::Edge& edge, const Vector2d& offset) {
            if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                geo::Arc2d out = *arc;
                out.center = out.center + offset;
                return out;
            }
            return std::visit([&](const auto& e) -> geo::BRep2d::Edge { return e.transformed(geo::translationMatrix(offset)); }, edge);
        }

        /// `shapes` united.  Those whose boxes, grown by `slack`, overlap,
        /// directly or through others, are united in pairs, neighbours
        /// first, then pairs of those, and so on, as BRep::stroked() joins
        /// strokes; the groups that are left cannot meet, so their loops are
        /// taken as they are.  Glyphs touch only their neighbours, if
        /// anything, so each union is of a few glyphs, and the rest of the
        /// text never comes into it.
        geo::BRep2d joined(std::vector<geo::BRep2d> shapes, double slack) {
            std::erase_if(shapes, [](const geo::BRep2d& shape) { return shape.loops.empty(); });
            std::vector<geo::Box2d> boxes;
            boxes.reserve(shapes.size());
            for (const geo::BRep2d& shape : shapes) {
                const geo::Box2d box = shape.boundingBox();
                boxes.push_back({box.start - Vector2d{slack, slack}, box.end + Vector2d{slack, slack}});
            }
            // Each shape's group, by the first shape in it found so far.
            std::vector<std::size_t> group(shapes.size());
            for (std::size_t i = 0; i < group.size(); ++i) {
                group[i] = i;
            }
            const auto root = [&](std::size_t i) {
                while (group[i] != i) {
                    i = group[i] = group[group[i]];
                }
                return i;
            };
            // In order of where their boxes start across, each shape against
            // those before it whose boxes reach it.
            std::vector<std::size_t> across(shapes.size());
            for (std::size_t i = 0; i < across.size(); ++i) {
                across[i] = i;
            }
            std::ranges::sort(across, [&](std::size_t a, std::size_t b) { return boxes[a].start.x() < boxes[b].start.x(); });
            std::vector<std::size_t> reaching;
            for (const std::size_t i : across) {
                std::erase_if(reaching, [&](std::size_t j) { return boxes[j].end.x() < boxes[i].start.x(); });
                for (const std::size_t j : reaching) {
                    if (boxes[j].start.y() <= boxes[i].end.y() && boxes[i].start.y() <= boxes[j].end.y()) {
                        const std::size_t a = root(i);
                        const std::size_t b = root(j);
                        group[std::max(a, b)] = std::min(a, b);
                    }
                }
                reaching.push_back(i);
            }

            std::vector<std::vector<std::size_t>> members(shapes.size());
            for (std::size_t i = 0; i < shapes.size(); ++i) {
                members[root(i)].push_back(i);
            }
            geo::BRep2d out;
            for (const auto& indices : members) {
                if (indices.empty()) {
                    continue;
                }
                std::vector<geo::BRep2d> parts;
                for (const std::size_t i : indices) {
                    parts.push_back(std::move(shapes[i]));
                }
                while (parts.size() > 1) {
                    std::vector<geo::BRep2d> pairs;
                    pairs.reserve((parts.size() + 1) / 2);
                    for (std::size_t i = 0; i + 1 < parts.size(); i += 2) {
                        pairs.push_back(parts[i].united(parts[i + 1]));
                    }
                    if (parts.size() % 2 == 1) {
                        pairs.push_back(std::move(parts.back()));
                    }
                    parts = std::move(pairs);
                }
                for (auto& loop : parts.front().loops) {
                    out.loops.push_back(std::move(loop));
                }
            }
            return out;
        }

        /// The glyphs of `laidOut` drawn as strokes, placed as placeLine
        /// places their lines, and stroked with round ends and joins at the
        /// font's `thickness`, or, without one, at the width the face draws
        /// them with.  Each glyph is stroked about its own origin, scaled and
        /// mirrored as its line is, and then moved into place.
        geo::BRep2d strokedCentreLines(const Text& text, const ScaledLayout& laidOut) {
            const auto& thickness = text.font.thickness;
            const double width = thickness && std::isfinite(*thickness) && *thickness > 0.0
                                     ? *thickness
                                     : laidOut.layout.strokeWidth * std::sqrt(laidOut.scaleX * laidOut.scaleY);
            std::vector<geo::BRep2d> glyphs;
            for (std::size_t i = 0; i < laidOut.layout.lines.size(); ++i) {
                const Matrix3x3d matrix = placeLine(text, laidOut, i).matrix;
                Matrix3x3d linear = matrix;
                linear[2, 0] = 0.0;
                linear[2, 1] = 0.0;
                for (const StrokedGlyph& glyph : laidOut.layout.lines[i].strokedGlyphs) {
                    if (glyph.centreLines.empty()) {
                        continue;
                    }
                    const std::shared_ptr<const geo::BRep2d> shape = strokedGlyph(glyph.centreLines, linear, width);
                    const Vector2d offset = geo::transformPoint(matrix, glyph.origin);
                    geo::BRep2d& placed = glyphs.emplace_back(*shape);
                    for (auto& loop : placed.loops) {
                        for (auto& edge : loop.edges) {
                            edge = moved(edge, offset);
                        }
                    }
                }
            }
            // Boxes a 64th of the stroke apart are well past what the unions
            // take as touching.
            return joined(std::move(glyphs), width / 64);
        }

        /// `shape`'s loops as polygons, each edge within `tolerance` of its
        /// chords (see BRep::flattened()).
        std::vector<geo::Polygon2d> flattened(const geo::BRep2d& shape, double tolerance) {
            std::vector<geo::Polygon2d> out;
            for (const auto& loop : shape.flattened(tolerance).loops) {
                if (loop.edges.empty()) {
                    continue;
                }
                geo::Polygon2d& polygon = out.emplace_back();
                polygon.points.push_back(geo::BRep2d::startPoint(loop.edges.front()));
                for (const auto& edge : loop.edges) {
                    polygon.points.push_back(geo::BRep2d::endPoint(edge));
                }
                // The walk ends back where the loop started.
                if (polygon.points.size() > 1 && (polygon.points.back() - polygon.points.front()).magnitude() <= tolerance) {
                    polygon.points.pop_back();
                }
                if (polygon.points.size() < 3) {
                    out.pop_back();
                }
            }
            return out;
        }

    }  // namespace

    Result<Vector2d> Font::measureText(const std::string& text, const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        const auto layout = layOutInFont(*this, text, fontPaths, useSystemFonts, {});
        if (!layout) {
            return std::unexpected(layout.error());
        }
        return layout->size();
    }

    Result<geo::OrientedBox2d> Text::measure(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        const auto size = font.measureText(text, fontPaths, useSystemFonts);
        if (!size) {
            return std::unexpected(size.error());
        }
        const Frame frame = frameOf(*this, *size);
        const geo::Box2d box{frame.topLeft, frame.topLeft + *size};
        return box.transformed(frame.matrix);
    }

    Result<std::vector<geo::Polygon2d>> Text::polygons(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        const auto laidOut = layOutInFont(font, text, fontPaths, useSystemFonts, {Outlines::Kind::Polygons, polygonTolerance});
        if (!laidOut) {
            return std::unexpected(laidOut.error());
        }
        std::vector<geo::Polygon2d> out;
        for (std::size_t i = 0; i < laidOut->layout.lines.size(); ++i) {
            const auto [matrix, reverse] = placeLine(*this, *laidOut, i);
            for (const auto& contour : laidOut->layout.lines[i].contours) {
                auto& placed = out.emplace_back(contour.transformed(matrix));
                if (reverse) {
                    std::ranges::reverse(placed.points);
                }
            }
        }
        const double tolerance = polygonTolerance * laidOut->layout.unitsPerEm * laidOut->scaleY;
        for (auto& polygon : flattened(strokedCentreLines(*this, *laidOut), tolerance)) {
            out.push_back(std::move(polygon));
        }
        return out;
    }

    Result<geo::BRep2d> Text::brep(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        return detail::textBRep(*this, fontPaths, useSystemFonts, false);
    }

    Result<geo::BRep2d> detail::textBRep(const Text& text, const std::vector<fs::path>& fontPaths, bool useSystemFonts, bool simplify) {
        const auto& font = text.font;
        const auto laidOut = layOutInFont(font, text.text, fontPaths, useSystemFonts, {Outlines::Kind::Curves, 0.0});
        if (!laidOut) {
            return std::unexpected(laidOut.error());
        }
        geo::BRep2d out;
        for (std::size_t i = 0; i < laidOut->layout.lines.size(); ++i) {
            const auto [matrix, reverse] = placeLine(text, *laidOut, i);
            for (const auto& loop : laidOut->layout.lines[i].loops) {
                auto& placed = out.loops.emplace_back(loop);
                for (auto& edge : placed.edges) {
                    edge = std::visit([&](const auto& e) -> geo::BRep2d::Edge { return e.transformed(matrix); }, edge);
                }
                if (reverse) {
                    reverseLoop(placed);
                }
            }
        }
        // Outline glyphs may overlap one another and the strokes; the strokes
        // alone are already one union.
        const bool outlines = !out.loops.empty();
        for (auto& loop : strokedCentreLines(text, *laidOut).loops) {
            out.loops.push_back(std::move(loop));
        }
        return simplify && outlines ? out.simplified() : out;
    }

}  // namespace kicad
