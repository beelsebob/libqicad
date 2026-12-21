/// @file
/// Measuring and outlining text in outline fonts: finding a face by name (in
/// given paths, then through Fontconfig), laying text out in it with FreeType
/// and HarfBuzz, and tracing its glyphs' outlines, flattened into polygons or
/// kept as curves.  KiCad's stroke font names are set in the default font
/// compiled into the library (FontR4), or an installed KiCadFont; FontR4 and
/// Inductance, the other font compiled in, can also be named.  Their glyphs
/// are stroked along the centre lines in their SVG tables, when they have
/// them, at the text's thickness.  Characters a face lacks are taken from the
/// fonts compiled in (FontR4, then Inductance), else from the installed face
/// Fontconfig picks for them, else drawn as the face's missing-glyph glyph.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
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
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/BRep.hpp"

#if QICAD_WITH_FONTS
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

namespace qicad {

#if QICAD_WITH_FONTS
    namespace detail {
        // The fonts compiled into the library, generated from
        // src/Fonts/FontR4.otf and src/Fonts/Inductance.otf.
        extern const unsigned char fontR4[];
        extern const std::size_t fontR4Size;
        extern const unsigned char inductanceFont[];
        extern const std::size_t inductanceFontSize;
    }  // namespace detail
#endif

    namespace {

        namespace fs = std::filesystem;

        std::unexpected<Error> failure(ErrorCode code, std::string message) {
            return std::unexpected(Error{code, std::move(message)});
        }

        /// The name of the default font compiled into the library.
        constexpr std::string_view defaultFontName = "FontR4";

        /// The names of the fonts compiled into the library, in the order
        /// characters a face lacks are looked for in them.  They are known by
        /// these names, not by the family names their files give.
        constexpr std::array<std::string_view, 2> builtInFontNames{defaultFontName, "Inductance"};

        bool isBuiltInFont(std::string_view name) {
            return std::ranges::find(builtInFontNames, name) != builtInFontNames.end();
        }

        /// The family an installed outline copy of KiCad's stroke font goes
        /// by, used for `KiCad Font` when it is found.
        constexpr std::string_view kicadFontName = "KiCadFont";

        /// How a font's face is found: the default font for no face (or an
        /// empty one) and `Default Font`; a font compiled in by its name;
        /// KiCadFont, if installed, else the default font, for `KiCad Font`;
        /// any other face by its name alone.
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
            return {*face, isBuiltInFont(*face)};
        }

        /// The tolerance curves are flattened within by Text::polygons, as a
        /// fraction of the font size: a micrometre in millimetre-high text,
        /// far below what a board or a plot resolves.
        constexpr double polygonTolerance = 0.001;

        /// What of the glyphs' outlines layOut keeps: none, contours with
        /// curves flattened within `tolerance` (a fraction of the em), or
        /// loops of lines and cubic Béziers that follow them exactly.
        struct Outlines {
            /// What the outlines of glyphs are wanted as.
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
        /// How a run of marked-up text is set: as it is, raised or lowered.
        enum class Script : char;

        /// A run of a line set alike: its text as shown, where it runs
        /// along the line, and its size and rise, in font units.
        struct LaidOutRun {
            std::size_t begin = 0;  ///< Where its text starts in the shown line.
            std::string text;
            double from = 0.0;
            double to = 0.0;
            double scale = 1.0;
            double rise = 0.0;
            Script script;
        };

        /// A line of text, its glyphs in place.
        struct LaidOutLine {
            double width = 0.0;
            std::vector<LaidOutRun> runs;
            /// Where each glyph starts along the line, in font units, by the
            /// byte of the shown line its cluster starts at.
            std::vector<std::pair<std::size_t, double>> clusters;
            std::vector<geo::Polygon2d> contours;
            std::vector<geo::BRep2d::Loop> loops;
            /// Where each outline glyph's loops begin among `loops`, in the order they were laid out.
            std::vector<std::size_t> glyphStarts;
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
            /// The face's cap height (its OS/2 table's), or 0 where it gives none.
            double capHeight = 0.0;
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

#if QICAD_WITH_FONTS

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

        /// The font compiled in by `name`, one of builtInFontNames.
        FaceLocation builtInFont(std::string_view name) {
            if (name == "Inductance") {
                return FaceLocation{{}, 0, {detail::inductanceFont, detail::inductanceFontSize}};
            }
            return FaceLocation{{}, 0, {detail::fontR4, detail::fontR4Size}};
        }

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
        /// the fonts compiled in, but the face, in turn, then (when system fonts
        /// may be used) the installed face Fontconfig picks for the character.
        /// What none of them has is drawn as the face's missing-glyph glyph.
        struct Fallbacks {
            bool useSystemFonts = false;
            bool bold = false;
            bool italic = false;
        };

        /// How text markup sets a face's scripts and overbars: KiCad's stroke font, or an outline
        /// face, whose em is 1.4 times the text's size.
        struct MarkupMetrics {
            double scriptScale = 1.0;      ///< Of a script's glyphs and advances.
            double superscriptRise = 0.0;  ///< In the text's size.
            double subscriptDrop = 0.0;    ///< In the text's size.
            /// The text's size (its height and width) in ems; none for a stroke face's, which is its
            /// cap height (see strokeSizePerEm()).
            std::optional<double> sizePerEm;
        };

        constexpr MarkupMetrics strokeMarkup{0.8, 0.28, 0.12, std::nullopt};
        constexpr MarkupMetrics outlineMarkup{0.64, 0.4032, 0.224, 1.0 / 1.4};

        /// A stroke face's text size in its ems: its cap height, so that capitals are as tall as the
        /// size, as the stroke font draws them; a face that gives no cap height has its em the size.
        double strokeSizePerEm(double capHeight, double unitsPerEm) {
            return capHeight > 0.0 && unitsPerEm > 0.0 ? capHeight / unitsPerEm : 1.0;
        }

        enum class Script : char {
            None,
            Super,
            Sub,
        };

        /// Part of a line of marked-up text drawn alike: the bytes from `begin` to `end` of the line
        /// shown, in one script, under the overbars `overbars`.
        struct MarkupRun {
            std::size_t begin = 0;
            std::size_t end = 0;
            Script script = Script::None;
            std::vector<std::size_t> overbars;
        };

        /// A line as its markup shows it: the text without the markup, in runs, and how many overbars.
        struct MarkedLine {
            std::string text;
            std::vector<MarkupRun> runs;
            std::size_t overbars = 0;
        };

        /// The bytes of the UTF-8 character at `at` in `text`: 1 for a byte
        /// that starts none.
        std::size_t utf8Length(std::string_view text, std::size_t at) {
            const auto lead = static_cast<unsigned char>(text[at]);
            const std::size_t length = lead < 0xC0 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
            return std::min(length, text.size() - at);
        }

        /// `line` as KiCad's text markup shows it: `~{...}` overbarred, `^{...}` superscript and
        /// `_{...}` subscript, nesting, each group ended by the first `}` after it; a subscript within a
        /// superscript or about it is a subscript, the sizes not compounding.  A group never closed, a
        /// `~`, `^` or `_` not followed by `{`, and braces outside a group are as they are.
        MarkedLine marked(std::string_view line) {
            // Which openings a `}` closes, innermost first.
            constexpr std::size_t none = std::string_view::npos;
            std::vector<std::size_t> closing(line.size(), none);
            std::vector<bool> closes(line.size(), false);
            std::vector<std::size_t> open;
            for (std::size_t i = 0; i < line.size(); ++i) {
                if ((line[i] == '~' || line[i] == '^' || line[i] == '_') && i + 1 < line.size() && line[i + 1] == '{') {
                    open.push_back(i);
                    ++i;
                } else if (line[i] == '}' && !open.empty()) {
                    closing[open.back()] = i;
                    closes[i] = true;
                    open.pop_back();
                }
            }
            struct Group {
                char kind;
                std::size_t overbar;
            };
            MarkedLine out;
            std::vector<Group> groups;
            for (std::size_t i = 0; i < line.size(); ++i) {
                if (closing[i] != none) {
                    groups.push_back({line[i], line[i] == '~' ? out.overbars++ : none});
                    ++i;
                    continue;
                }
                if (closes[i]) {
                    groups.pop_back();
                    continue;
                }
                Script script = Script::None;
                std::vector<std::size_t> overbars;
                for (const Group& group : groups) {
                    if (group.kind == '_') {
                        script = Script::Sub;
                    } else if (group.kind == '^' && script == Script::None) {
                        script = Script::Super;
                    } else if (group.kind == '~') {
                        overbars.push_back(group.overbar);
                    }
                }
                if (out.runs.empty() || out.runs.back().script != script || out.runs.back().overbars != overbars) {
                    out.runs.push_back({out.text.size(), out.text.size(), script, std::move(overbars)});
                }
                out.text.push_back(line[i]);
                out.runs.back().end = out.text.size();
            }
            return out;
        }

        /// A face opened for shaping: FreeType's face, HarfBuzz's font of it,
        /// and its SVG table when centre lines are wanted from it.  The font
        /// is destroyed before the face it refers to.
        struct OpenedFace {
            FaceLocation location;
            FacePtr face;
            HarfBuzzFontPtr font;
            std::vector<unsigned char> svgTable;
        };

        /// An opened face as one layout shapes text in it, with the scale from
        /// its units to those of the face the text is laid out in.
        struct ShapingFace {
            FT_Face face = nullptr;
            hb_font_t* font = nullptr;
            std::span<const unsigned char> svgTable;
            double scale = 1.0;
            const FaceLocation* location = nullptr;  ///< Where the face is, which its glyphs are cached by.
        };

        Result<OpenedFace> openShapingFace(FT_Library library, const FaceLocation& location, bool loadSvg) {
            OpenedFace out;
            out.location = location;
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

        /// The faces text has been laid out in on one thread, kept open with
        /// their HarfBuzz fonts, so that each is opened once rather than for
        /// every layout: opening a face reads its file, and HarfBuzz works out
        /// what it needs to shape in a font (an AAT face's state tables, say)
        /// on the first text it shapes, which costs far more than laying out
        /// most text.  FreeType's faces may not be used on two threads at
        /// once, so each thread keeps its own, opened by its own library.
        ///
        /// Faces are kept by file (or memory) and index, so a font file
        /// replaced while the program runs goes on being read as it was until
        /// the faces are forgotten: past keptFaces, at the start of a layout.
        class FaceCache {
        public:
            /// How many faces a thread keeps: past that they are all
            /// forgotten, and opened again as text needs them.
            static constexpr std::size_t keptFaces = 32;

            FaceCache() {
                FT_Library library = nullptr;
                if (FT_Init_FreeType(&library) == 0) {
                    _library.reset(library);
                }
            }

            /// Null when FreeType could not be initialized.
            [[nodiscard]] FT_Library library() const noexcept { return _library.get(); }

            /// The face at `location`, opened (with its SVG table, when
            /// `loadSvg`) the first time it is asked for.  It stays open until
            /// forget() is next called.
            Result<ShapingFace> shaping(const FaceLocation& location, bool loadSvg) {
                Key key{location.file, location.index, location.memory.data(), loadSvg};
                auto found = _faces.find(key);
                if (found == _faces.end()) {
                    auto opened = openShapingFace(_library.get(), location, loadSvg);
                    if (!opened) {
                        return std::unexpected(opened.error());
                    }
                    found = _faces.emplace(std::move(key), std::make_unique<OpenedFace>(std::move(*opened))).first;
                }
                const OpenedFace& face = *found->second;
                return ShapingFace{face.face.get(), face.font.get(), face.svgTable, 1.0, &face.location};
            }

            /// Forgets the faces when there are more than keptFaces.  Only
            /// between layouts: a layout holds its faces as it goes.
            void trim() {
                if (_faces.size() > keptFaces) {
                    _faces.clear();
                }
            }

        private:
            using Key = std::tuple<fs::path, FT_Long, const unsigned char*, bool>;

            // Declared first, so destroyed after the faces it opened.
            LibraryPtr _library;
            std::map<Key, std::unique_ptr<OpenedFace>> _faces;
        };

        FaceCache& faceCache() {
            thread_local FaceCache cache;
            return cache;
        }

        /// Glyphs' outlines as appendLoops() traces them, in their faces' own
        /// units at the origin, kept on one thread by face (file or memory,
        /// and index) and glyph, so that a glyph is traced once on each thread
        /// however often it is laid out there.  Kept per thread, as FaceCache
        /// keeps faces, so nothing is shared between threads.  Faces are kept
        /// by file, as FaceCache keeps them, so a font file replaced while the
        /// program runs is drawn as it was until the outlines are next cleared.
        class GlyphOutlines {
        public:
            /// How many glyphs' outlines a thread keeps, at a kilobyte or so
            /// each: past that they are all forgotten and traced again as they
            /// are laid out.
            static constexpr std::size_t keptGlyphs = 16384;

            /// Glyph `glyph` of `from`'s outline, traced the first time it is
            /// asked for.  Valid until the next call.
            Result<const std::vector<geo::BRep2d::Loop>*> outline(const ShapingFace& from, FT_UInt glyph) {
                Key key{from.location->file, from.location->index, from.location->memory.data(), glyph};
                if (const auto found = _outlines.find(key); found != _outlines.end()) {
                    return &found->second;
                }
                std::vector<geo::BRep2d::Loop> traced;
                if (auto added = appendLoops(from.face, glyph, {0.0, 0.0}, traced); !added) {
                    return std::unexpected(added.error());
                }
                if (_outlines.size() >= keptGlyphs) {
                    _outlines.clear();
                }
                return &_outlines.emplace(std::move(key), std::move(traced)).first->second;
            }

        private:
            using Key = std::tuple<fs::path, FT_Long, const unsigned char*, FT_UInt>;
            std::map<Key, std::vector<geo::BRep2d::Loop>> _outlines;
        };

        GlyphOutlines& glyphOutlines() {
            thread_local GlyphOutlines outlines;
            return outlines;
        }

        /// Glyph `glyph` of `from` as appendLoops() would append it, traced
        /// once on this thread (see GlyphOutlines) and then moved and scaled
        /// into place.
        Result<void> appendCachedLoops(const ShapingFace& from, FT_UInt glyph, const geo::Vector<2, double>& origin,
                                       std::vector<geo::BRep2d::Loop>& loops, double scale) {
            if (from.location == nullptr) {
                return appendLoops(from.face, glyph, origin, loops, scale);
            }
            const auto outline = glyphOutlines().outline(from, glyph);
            if (!outline) {
                return std::unexpected(outline.error());
            }
            const Matrix3x3d placed = geo::translationMatrix(Vector2d{origin.x(), origin.y()}) * geo::scaleMatrix(Vector2d{scale, scale});
            for (const auto& loop : **outline) {
                geo::BRep2d::Loop& out = loops.emplace_back();
                out.edges.reserve(loop.edges.size());
                for (const auto& edge : loop.edges) {
                    out.edges.push_back(std::visit([&](const auto& e) -> geo::BRep2d::Edge { return e.transformed(placed); }, edge));
                }
            }
            return {};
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

        /// `markup`, where given, is how text markup in `text` is drawn; else the text is as it is.
        Result<Layout> layOut(FaceCache& faces, const FaceLocation& location, std::string_view faceName, std::string_view text, Outlines outlines = {},
                              Fallbacks fallbacks = {}, const MarkupMetrics* markup = nullptr) {
            const bool wantSvg = outlines.centreLines && outlines.kind != Outlines::Kind::None;
            auto opened = faces.shaping(location, wantSvg);
            if (!opened) {
                return std::unexpected(opened.error());
            }
            const ShapingFace primary = *opened;
            FT_Face face = primary.face;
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
            if (const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2)); os2 != nullptr && os2->version >= 2) {
                layout.capHeight = static_cast<double>(os2->sCapHeight);
            }
            // The text's size in the face's units, as markup places scripts and overbars by it.
            const double markupSize =
                markup == nullptr ? 0.0 : markup->sizePerEm.value_or(strokeSizePerEm(layout.capHeight, layout.unitsPerEm)) * layout.unitsPerEm;

            // Fallback faces, opened when first needed (see FaceCache) and
            // kept by file and index with their scales; a face that cannot be
            // opened is kept as null.
            std::vector<std::pair<FaceLocation, std::unique_ptr<ShapingFace>>> fallbackFaces;
            const auto fallbackFace = [&](const FaceLocation& at) -> ShapingFace* {
                for (auto& [known, kept] : fallbackFaces) {
                    if (known.file == at.file && known.index == at.index && known.memory.data() == at.memory.data()) {
                        return kept.get();
                    }
                }
                auto shaping = faces.shaping(at, wantSvg);
                std::unique_ptr<ShapingFace> kept;
                if (shaping) {
                    kept = std::make_unique<ShapingFace>(*shaping);
                    kept->scale = layout.unitsPerEm / static_cast<double>(kept->face->units_per_EM);
                    // A stroke face's glyphs are as tall as the size by their cap heights, so another
                    // stroke face's are scaled to the same cap height where both give one.
                    if (outlines.centreLines && layout.capHeight > 0.0) {
                        if (const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(kept->face, FT_SFNT_OS2));
                            os2 != nullptr && os2->version >= 2 && os2->sCapHeight > 0) {
                            kept->scale = layout.capHeight / static_cast<double>(os2->sCapHeight);
                        }
                    }
                }
                return fallbackFaces.emplace_back(at, std::move(kept)).second.get();
            };

            std::size_t start = 0;
            while (true) {
                const std::size_t newline = text.find('\n', start);
                std::string_view line = text.substr(start, newline == std::string_view::npos ? text.npos : newline - start);
                if (line.ends_with('\r')) {
                    line.remove_suffix(1);
                }
                LaidOutLine& laidOut = layout.lines.emplace_back();

                // The line as its markup shows it, a run at a time: scripts smaller and raised or
                // lowered, and where each overbar runs from and to.
                const MarkedLine shown = markup ? marked(line) : MarkedLine{std::string(line), {MarkupRun{0, line.size(), Script::None, {}}}, 0};
                line = shown.text;
                double advance = 0.0;  // In the face's units, 26.6.
                double runScale = 1.0;
                double runRise = 0.0;  // In the face's units.
                std::vector<std::pair<double, double>> bars(shown.overbars, {std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest()});
                for (const MarkupRun& run : shown.runs) {
                if (run.begin == run.end) {
                    continue;
                }
                runScale = run.script == Script::None || !markup ? 1.0 : markup->scriptScale;
                runRise = !markup || run.script == Script::None ? 0.0
                          : run.script == Script::Super        ? markup->superscriptRise * markupSize
                                                               : -markup->subscriptDrop * markupSize;
                for (const std::size_t bar : run.overbars) {
                    bars[bar].first = std::min(bars[bar].first, advance / 64.0);
                }
                const double runStart = advance / 64.0;
                if (!shape(buffer.get(), primary.font, line, run.begin, run.end - run.begin)) {
                    return failure(ErrorCode::RenderingFailed, "cannot allocate a text buffer");
                }
                unsigned int count = 0;
                const hb_glyph_info_t* glyphs = hb_buffer_get_glyph_infos(buffer.get(), &count);
                const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buffer.get(), &count);

                // Adds glyph `glyph` of `from` at the pen, offset by `position`, at the run's size and height.
                const auto place = [&](const ShapingFace& from, hb_codepoint_t glyph, const hb_glyph_position_t& position, std::uint32_t cluster) -> Result<void> {
                    const double scale = from.scale * runScale;
                    laidOut.clusters.emplace_back(cluster, advance / 64.0);
                    const geo::Vector<2, double> origin{(advance + position.x_offset * scale) / 64.0, position.y_offset * scale / 64.0 + runRise};
                    advance += position.x_advance * scale;
                    std::optional<detail::svg::CentreLines> strokes;
                    if (!from.svgTable.empty()) {
                        strokes = detail::svg::centreLines(from.svgTable, glyph);
                    }
                    if (strokes) {
                        if (scale != 1.0) {
                            const auto matrix = geo::scaleMatrix(Vector2d{scale, scale});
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
                        FT_Face ftFace = from.face;
                        if (outlines.kind == Outlines::Kind::Curves) {
                            laidOut.glyphStarts.push_back(laidOut.loops.size());
                        }
                        const auto added = outlines.kind == Outlines::Kind::Curves
                                               ? appendCachedLoops(from, glyph, origin, laidOut.loops, scale)
                                               : appendOutline(ftFace, glyph, origin, outlines.tolerance * layout.unitsPerEm, laidOut.contours, scale);
                        // The missing-glyph glyph may well be blank.
                        if (!added && glyph != 0) {
                            return failure(added.error().code, detail::quotedName(faceName) + ": " + added.error().message);
                        }
                    }
                    return {};
                };

                for (unsigned int i = 0; i < count;) {
                    if (glyphs[i].codepoint != 0) {
                        if (auto placed = place(primary, glyphs[i].codepoint, positions[i], glyphs[i].cluster); !placed) {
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
                    std::size_t runEnd = run.end;
                    for (unsigned int j = 0; j < count; ++j) {
                        if (glyphs[j].cluster > last) {
                            runEnd = std::min<std::size_t>(runEnd, glyphs[j].cluster);
                        }
                    }

                    std::vector<FaceLocation> candidates;
                    for (const std::string_view builtIn : builtInFontNames) {
                        if (FaceLocation candidate = builtInFont(builtIn); candidate.memory.data() != location.memory.data()) {
                            candidates.push_back(std::move(candidate));
                        }
                    }
                    if (fallbacks.useSystemFonts) {
                        if (auto covering = findCoveringOnSystem(codePointAt(line, first), fallbacks.bold, fallbacks.italic)) {
                            candidates.push_back(std::move(*covering));
                        }
                    }
                    bool placedRun = false;
                    for (const FaceLocation& candidate : candidates) {
                        ShapingFace* fallback = fallbackFace(candidate);
                        if (!fallback || !shape(fallbackBuffer.get(), fallback->font, line, first, runEnd - first)) {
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
                            if (auto placed = place(*fallback, fallbackGlyphs[j].codepoint, fallbackPositions[j], fallbackGlyphs[j].cluster); !placed) {
                                return std::unexpected(placed.error());
                            }
                        }
                        placedRun = true;
                        break;
                    }
                    if (!placedRun) {
                        for (unsigned int j = i; j < end; ++j) {
                            if (auto placed = place(primary, 0, positions[j], glyphs[j].cluster); !placed) {
                                return std::unexpected(placed.error());
                            }
                        }
                    }
                    i = end;
                }
                for (const std::size_t bar : run.overbars) {
                    bars[bar].second = std::max(bars[bar].second, advance / 64.0);
                }
                laidOut.runs.push_back({run.begin, std::string(line.substr(run.begin, run.end - run.begin)), runStart, advance / 64.0, runScale, runRise,
                                        markup ? run.script : Script::None});
                }
                // Each overbar a stroke from a tenth of the size in from its run's start to as far short of
                // its end, 1.23 times the size above the baseline: of the text's size, whatever its scripts.
                if (markup) {
                    const double size = markupSize;
                    for (const auto& [from, to] : bars) {
                        if (to - from > 0.2 * size) {
                            geo::BRep2d::Loop bar;
                            bar.edges.emplace_back(geo::Line2d{Point2d{from + 0.1 * size, 1.23 * size}, Point2d{to - 0.1 * size, 1.23 * size}});
                            laidOut.strokedGlyphs.push_back({{0.0, 0.0}, {std::move(bar)}});
                        }
                    }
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

        constexpr double nanometresPerMillimetre = 1e6;

        /// `text` laid out in `font`'s outline face (found as
        /// Font::measureText describes), with the scale from font units to
        /// millimetres on each axis and the distance between baselines in font
        /// units, with the glyph outlines `outlines` asks for.
        struct ScaledLayout {
            /// Where an outline face's baselines go: not by the face's metrics, but by the text's
            /// requested height alone, in whole internal units (nanometres).
            struct Placement {
                std::int64_t height = 0;  ///< The requested height, H.
                std::int64_t pitch = 0;   ///< From one baseline to the next, truncate(1.68 H L).
                std::int64_t block = 0;   ///< What is centred or justified, truncate(1.17 H) + (N - 1) pitch.

                /// The first baseline's distance below the anchor, in millimetres, for `vertical`.
                [[nodiscard]] double firstBaseline(VerticalJustification vertical) const {
                    std::int64_t below = height - block / 2;
                    if (vertical == VerticalJustification::Top) {
                        below = height;
                    } else if (vertical == VerticalJustification::Bottom) {
                        below = height - block;
                    }
                    return static_cast<double>(below) / nanometresPerMillimetre;
                }
            };

            Layout layout;
            double scaleX = 0.0;
            double scaleY = 0.0;
            double pitch = 0.0;  ///< Between baselines in font units, where placement doesn't say.
            std::optional<Placement> placement;  ///< An outline face's; none for the stroke font.

            /// The distance between baselines, in millimetres.
            [[nodiscard]] double pitchInMillimetres() const {
                return placement ? static_cast<double>(placement->pitch) / nanometresPerMillimetre : pitch * scaleY;
            }

            /// The size of the text, in millimetres: from the face's ascender over the first line to
            /// its descender under the last.
            [[nodiscard]] Vector2d size() const {
                const double lastBaseline = pitchInMillimetres() * static_cast<double>(layout.lines.size() - 1);
                return {layout.width * scaleX, (layout.ascender - layout.descender) * scaleY + lastBaseline};
            }
        };

        /// `markup`: whether `text` is drawn as its markup shows it (see Text::markup).
        Result<ScaledLayout> layOutInFont(const Font& font, const std::string& text, const std::vector<fs::path>& fontPaths, bool useSystemFonts,
                                          Outlines outlines, bool markup = false) {
            const auto positive = [](const std::optional<double>& value) {
                return value && std::isfinite(*value) && *value > 0.0;
            };
            if ((font.height && !positive(font.height)) || (font.width && !positive(font.width)) || (!font.height && !font.width)) {
                return failure(ErrorCode::InvalidArgument, "the font size must be positive to measure text");
            }
            if (!detail::isValidUtf8(text)) {
                return failure(ErrorCode::InvalidEncoding, "the text to measure is not valid UTF-8");
            }
#if QICAD_WITH_FONTS
            // Faces are kept between layouts on this thread; see FaceCache.
            FaceCache& faces = faceCache();
            faces.trim();
            if (!faces.library()) {
                return failure(ErrorCode::RenderingFailed, "FreeType could not be initialized");
            }

            const FaceRequest request = faceRequest(font.face);
            outlines.centreLines = request.fallBackToDefault;
            std::string name = request.name;
            const bool wantBold = font.bold.value_or(false);
            const bool wantItalic = font.italic.value_or(false);
            std::optional<FaceLocation> location;
            for (const auto& path : isBuiltInFont(name) ? std::vector<fs::path>{} : fontPaths) {
                if ((location = findInPath(faces.library(), path, name, wantBold, wantItalic))) {
                    break;
                }
            }
            if (!location && useSystemFonts && !isBuiltInFont(name)) {
                location = findOnSystem(name, wantBold, wantItalic);
            }
            if (!location && request.fallBackToDefault) {
                if (!isBuiltInFont(name)) {
                    name = std::string(defaultFontName);
                }
                location = builtInFont(name);
            }
            if (!location) {
                return failure(ErrorCode::FontNotFound, "no font named " + detail::quotedName(name) + " was found" +
                                                            (fontPaths.empty() ? "" : " in the font paths") +
                                                            (useSystemFonts ? (fontPaths.empty() ? " on the system" : " or on the system") : ""));
            }

            auto layout = layOut(faces, *location, name, text, outlines, {useSystemFonts, wantBold, wantItalic},
                                 markup ? (request.fallBackToDefault ? &strokeMarkup : &outlineMarkup) : nullptr);
            if (!layout) {
                return std::unexpected(layout.error());
            }
            // An outline face's em is 1.4 times the text's size, on each axis apart: the size is no height
            // the glyphs have, which are the face's own.  The stroke font draws its capitals as tall as
            // the size, so a face standing in for it (the default face, or an installed KiCadFont) has
            // its cap height the size (see strokeSizePerEm()).
            const double emPerSize = request.fallBackToDefault ? 1.0 / strokeSizePerEm(layout->capHeight, layout->unitsPerEm) : 1.4;
            const double emHeight = emPerSize * font.height.value_or(font.width.value_or(0.0));
            const double emWidth = emPerSize * font.width.value_or(font.height.value_or(0.0));
            ScaledLayout out{std::move(*layout), 0.0, 0.0, 0.0, std::nullopt};
            out.scaleX = emWidth / out.layout.unitsPerEm;
            out.scaleY = emHeight / out.layout.unitsPerEm;
            out.pitch = out.layout.lineHeight * font.lineSpacing.value_or(1.0);
            if (!request.fallBackToDefault) {
                // An outline face's baselines are placed by the requested height alone, in whole
                // internal units, with the face's metrics left to say only where the ink lies.
                ScaledLayout::Placement placement;
                placement.height = std::llround(font.height.value_or(font.width.value_or(0.0)) * nanometresPerMillimetre);
                placement.pitch = static_cast<std::int64_t>(1.68 * static_cast<double>(placement.height) * font.lineSpacing.value_or(1.0));
                placement.block = static_cast<std::int64_t>(1.17 * static_cast<double>(placement.height)) +
                                  static_cast<std::int64_t>(out.layout.lines.size() - 1) * placement.pitch;
                out.placement = placement;
            }
            return out;
#else
            (void)fontPaths;
            (void)useSystemFonts;
            (void)outlines;
            return failure(ErrorCode::RenderingFailed, "this build of qicad has no font support");
#endif
        }

        /// Where text of `size` sits in its own frame, by `text`'s
        /// justification (see Text::measure): the top left of its box before
        /// mirroring and turning, and the matrix that mirrors and turns it.
        struct Frame {
            Vector2d topLeft;
            Matrix3x3d matrix;
        };

        Frame frameOf(const Text& text, const ScaledLayout& laidOut) {
            const Vector2d size = laidOut.size();
            const Justification justify = text.justification.value_or(Justification{});
            double left = -size.x() / 2.0;
            if (justify.horizontal == HorizontalJustification::Left) {
                left = 0.0;
            } else if (justify.horizontal == HorizontalJustification::Right) {
                left = -size.x();
            }
            double top = -size.y() / 2.0;
            if (laidOut.placement) {
                top = laidOut.placement->firstBaseline(justify.vertical) - laidOut.layout.ascender * laidOut.scaleY;
            } else if (justify.vertical == VerticalJustification::Top) {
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
            const Frame frame = frameOf(text, laidOut);
            const Justification justify = text.justification.value_or(Justification{});
            const double width = laidOut.layout.lines[index].width * laidOut.scaleX;
            double indent = (size.x() - width) / 2.0;
            if (justify.horizontal == HorizontalJustification::Left) {
                indent = 0.0;
            } else if (justify.horizontal == HorizontalJustification::Right) {
                indent = size.x() - width;
            }
            const double baseline = laidOut.layout.ascender * laidOut.scaleY + laidOut.pitchInMillimetres() * static_cast<double>(index);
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
        /// The width the strokes of `laidOut`, set as `text`, are drawn at:
        /// the font's `thickness`, or, without one, the width the face draws
        /// them with.
        double strokeWidthOf(const Text& text, const ScaledLayout& laidOut) {
            const auto& thickness = text.font.thickness;
            double width = thickness && std::isfinite(*thickness) && *thickness > 0.0 ? *thickness
                                                                                      : laidOut.layout.strokeWidth * std::sqrt(laidOut.scaleX * laidOut.scaleY);
            // *Overbars over an outline face with no thickness given: an eighth of the size, as the
            // stroke font's default pen.
            if (!(width > 0.0)) {
                width = text.font.height.value_or(text.font.width.value_or(0.0)) / 8.0;
            }
            return width;
        }

        /// The matrix placing line `index` of `laidOut`, as placeLine() places
        /// it, less its move: what a glyph's strokes are worked out by.
        Matrix3x3d linearOfLine(const Text& text, const ScaledLayout& laidOut, std::size_t index) {
            Matrix3x3d linear = placeLine(text, laidOut, index).matrix;
            linear[2, 0] = 0.0;
            linear[2, 1] = 0.0;
            return linear;
        }

        geo::BRep2d strokedCentreLines(const Text& text, const ScaledLayout& laidOut) {
            const double width = strokeWidthOf(text, laidOut);
            std::vector<geo::BRep2d> glyphs;
            for (std::size_t i = 0; i < laidOut.layout.lines.size(); ++i) {
                const Matrix3x3d matrix = placeLine(text, laidOut, i).matrix;
                const Matrix3x3d linear = linearOfLine(text, laidOut, i);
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
        const auto laidOut = layOutInFont(font, text, fontPaths, useSystemFonts, {}, markup);
        if (!laidOut) {
            return std::unexpected(laidOut.error());
        }
        const Vector2d size = laidOut->size();
        const Frame frame = frameOf(*this, *laidOut);
        const geo::Box2d box{frame.topLeft, frame.topLeft + size};
        return box.transformed(frame.matrix);
    }

    Result<std::vector<geo::Polygon2d>> Text::polygons(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        const auto laidOut = layOutInFont(font, text, fontPaths, useSystemFonts, {Outlines::Kind::Polygons, polygonTolerance}, markup);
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

    Result<void> Font::prepareGlyphs(std::string_view characters, const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        Text set;
        set.font = *this;
        set.text = std::string(characters);
        set.markup = false;
        // Glyphs as drawn unmirrored, which is how the strokes of most text are kept.
        set.justification.reset();
        const auto laidOut = layOutInFont(set.font, set.text, fontPaths, useSystemFonts, {Outlines::Kind::Curves, 0.0});
        if (!laidOut) {
            return std::unexpected(laidOut.error());
        }
        // Laying it out traced each outline glyph into this thread's outlines; a stroke font's are
        // stroked here, at this size and width, into the strokes every thread shares.
        const double pen = strokeWidthOf(set, *laidOut);
        for (std::size_t i = 0; i < laidOut->layout.lines.size(); ++i) {
            const Matrix3x3d linear = linearOfLine(set, *laidOut, i);
            for (const StrokedGlyph& glyph : laidOut->layout.lines[i].strokedGlyphs) {
                if (!glyph.centreLines.empty()) {
                    static_cast<void>(strokedGlyph(glyph.centreLines, linear, pen));
                }
            }
        }
        return {};
    }

    Result<geo::BRep2d> Text::brep(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        return detail::textBRep(*this, fontPaths, useSystemFonts, false);
    }

    Result<std::vector<geo::BRep2d>> detail::textGlyphs(const Text& text, const std::vector<fs::path>& fontPaths, bool useSystemFonts) {
        const auto laidOut = layOutInFont(text.font, text.text, fontPaths, useSystemFonts, {Outlines::Kind::Curves, 0.0}, text.markup);
        if (!laidOut) {
            return std::unexpected(laidOut.error());
        }
        std::vector<geo::BRep2d> out;
        for (std::size_t i = 0; i < laidOut->layout.lines.size(); ++i) {
            const auto [matrix, reverse] = placeLine(text, *laidOut, i);
            const auto& line = laidOut->layout.lines[i];
            for (std::size_t g = 0; g < line.glyphStarts.size(); ++g) {
                const std::size_t from = line.glyphStarts[g];
                const std::size_t to = g + 1 < line.glyphStarts.size() ? line.glyphStarts[g + 1] : line.loops.size();
                geo::BRep2d glyph;
                for (std::size_t k = from; k < to; ++k) {
                    auto& placed = glyph.loops.emplace_back(line.loops[k]);
                    for (auto& edge : placed.edges) {
                        edge = std::visit([&](const auto& e) -> geo::BRep2d::Edge { return e.transformed(matrix); }, edge);
                    }
                    if (reverse) {
                        reverseLoop(placed);
                    }
                }
                if (!glyph.loops.empty()) {
                    out.push_back(std::move(glyph));
                }
            }
        }
        return out;
    }

    Result<std::vector<detail::TextLine>> detail::textLines(const Text& text, const std::vector<fs::path>& fontPaths, bool useSystemFonts) {
        const auto laidOut = layOutInFont(text.font, text.text, fontPaths, useSystemFonts, {}, text.markup);
        if (!laidOut) {
            return std::unexpected(laidOut.error());
        }
        const double ascender = laidOut->layout.ascender;
        if (!(ascender > 0.0)) {
            return std::vector<detail::TextLine>{};
        }
        std::vector<detail::TextLine> out;
        for (std::size_t i = 0; i < laidOut->layout.lines.size(); ++i) {
            // Runs set alike, one piece each over its stretch of the line, its
            // characters as written: a script copies as plain text, so that
            // I^{2}C is found by searching for I2C.
            const auto& runs = laidOut->layout.lines[i].runs;
            const Matrix3x3d line = placeLine(text, *laidOut, i).matrix;
            for (std::size_t r = 0; r < runs.size();) {
                std::size_t end = r + 1;
                std::string piece = runs[r].text;
                while (end < runs.size() && runs[end].script == runs[r].script && runs[end].rise == runs[r].rise && runs[end].scale == runs[r].scale) {
                    piece += runs[end].text;
                    ++end;
                }
                const double from = runs[r].from;
                const double to = runs[end - 1].to;
                // Each character's share of the piece's width: from where its
                // glyph starts to where the next character's does, a character
                // in another's cluster (a mark, a ligature's second letter)
                // taking none.  Text set against the way the line runs, or
                // shaped out of order, is spread evenly instead.
                std::vector<double> advances;
                if (to > from) {
                    const auto& clusters = laidOut->layout.lines[i].clusters;
                    std::vector<double> starts;
                    for (std::size_t at = 0; at < piece.size();) {
                        const std::size_t byte = runs[r].begin + at;
                        double start = starts.empty() ? from : starts.back();
                        bool found = false;
                        for (const auto& [cluster, x] : clusters) {
                            if (cluster == byte) {
                                start = found ? std::min(start, x) : x;
                                found = true;
                            }
                        }
                        starts.push_back(start);
                        at += utf8Length(piece, at);
                    }
                    bool ordered = true;
                    for (std::size_t k = 0; k < starts.size(); ++k) {
                        const double next = k + 1 < starts.size() ? starts[k + 1] : to;
                        ordered = ordered && next >= starts[k];
                        advances.push_back((next - starts[k]) / (to - from));
                    }
                    if (!ordered) {
                        advances.clear();
                    }
                }
                if (!piece.empty() && to != from) {
                    // Font units have y up from the baseline: the square's top
                    // at the ascender, its baseline 0.8 of the way down.  Every
                    // piece sits on the line's baseline, at its size, so that
                    // viewers read the line as one: a raised or lowered run is
                    // only along it.
                    const Matrix3x3d box = geo::translationMatrix(Vector2d{from, ascender}) * geo::scaleMatrix(Vector2d{to - from, -ascender / 0.8});
                    out.push_back({std::move(piece), line * box, std::move(advances)});
                }
                r = end;
            }
        }
        return out;
    }

    Result<geo::BRep2d> detail::textBRep(const Text& text, const std::vector<fs::path>& fontPaths, bool useSystemFonts, bool simplify) {
        const auto& font = text.font;
        const auto laidOut = layOutInFont(font, text.text, fontPaths, useSystemFonts, {Outlines::Kind::Curves, 0.0}, text.markup);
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

}  // namespace qicad
