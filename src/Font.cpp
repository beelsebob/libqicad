// Measuring text in outline fonts: finding a face by name (in given paths,
// then through Fontconfig) and laying text out in it with FreeType and
// HarfBuzz.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Detail/Paths.hpp"
#include "Detail/Reader.hpp"
#include "KiCad/Drawing.hpp"

#if KICAD_RW_WITH_FONTS
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SFNT_NAMES_H
#include FT_TRUETYPE_IDS_H
#include <hb-ft.h>
#include <hb.h>
#endif

namespace kicad {

    namespace {

        namespace fs = std::filesystem;

        std::unexpected<Error> failure(ErrorCode code, std::string message) {
            return std::unexpected(Error{code, std::move(message)});
        }

        /// Whether `face` names one of KiCad's stroke fonts rather than an
        /// outline face.
        bool isStrokeFont(const std::optional<std::string>& face) {
            return !face || face->empty() || *face == "KiCad Font" || *face == "Default Font";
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
        };

        FacePtr openFace(FT_Library library, const FaceLocation& location) {
            FT_Face face = nullptr;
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
                const auto face = openFace(library, {file, index});
                if (!face) {
                    return;
                }
                count = face->num_faces;
                if (!FT_IS_SCALABLE(face.get()) || !hasName(face.get(), name)) {
                    continue;
                }
                const int distance = styleDistance(face.get(), bold, italic);
                if (!best || distance < best->distance) {
                    best = Candidate{{file, index}, distance};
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
        std::optional<FaceLocation> findOnSystem(std::string_view name, bool bold, bool italic) {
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
            return FaceLocation{detail::fromUtf8(reinterpret_cast<const char*>(file)), index};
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

        std::string describeCodePoint(char32_t cp) {
            char buffer[16];
            std::snprintf(buffer, sizeof buffer, "U+%04X", static_cast<unsigned>(cp));
            return buffer;
        }

        /// `text`, split at `\n` (with a `\r` before it dropped), laid out in
        /// the face at `location`, in font units: the advance of the widest
        /// line, the face's vertical metrics and the number of lines.
        struct Layout {
            double width = 0.0;
            double ascender = 0.0;
            double descender = 0.0;
            double lineHeight = 0.0;
            double unitsPerEm = 0.0;
            std::size_t lines = 0;
        };

        Result<Layout> layOut(FT_Library library, const FaceLocation& location, std::string_view faceName, std::string_view text) {
            const auto face = openFace(library, location);
            if (!face) {
                return failure(ErrorCode::RenderingFailed,
                               detail::quoted(location.file) + ": cannot be read as a font (face " + std::to_string(location.index) + ")");
            }
            if (!FT_IS_SCALABLE(face.get()) || face->units_per_EM == 0) {
                return failure(ErrorCode::RenderingFailed, detail::quoted(location.file) + ": not an outline font");
            }
            // One pixel per font unit, so HarfBuzz positions are font units in 26.6.
            if (FT_Set_Char_Size(face.get(), 0, static_cast<FT_F26Dot6>(face->units_per_EM) * 64, 72, 72) != 0) {
                return failure(ErrorCode::RenderingFailed, detail::quoted(location.file) + ": cannot be scaled");
            }
            const HarfBuzzFontPtr font(hb_ft_font_create_referenced(face.get()));
            hb_ft_font_set_load_flags(font.get(), FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP);
            const BufferPtr buffer(hb_buffer_create());
            if (!hb_buffer_allocation_successful(buffer.get())) {
                return failure(ErrorCode::RenderingFailed, "cannot allocate a text buffer");
            }

            Layout layout;
            layout.ascender = static_cast<double>(face->ascender);
            layout.descender = static_cast<double>(face->descender);
            layout.lineHeight = static_cast<double>(face->height);
            layout.unitsPerEm = static_cast<double>(face->units_per_EM);
            std::size_t start = 0;
            while (true) {
                const std::size_t newline = text.find('\n', start);
                std::string_view line = text.substr(start, newline == std::string_view::npos ? text.npos : newline - start);
                if (line.ends_with('\r')) {
                    line.remove_suffix(1);
                }
                ++layout.lines;

                hb_buffer_clear_contents(buffer.get());
                hb_buffer_add_utf8(buffer.get(), line.data(), static_cast<int>(line.size()), 0, static_cast<int>(line.size()));
                hb_buffer_guess_segment_properties(buffer.get());
                hb_shape(font.get(), buffer.get(), nullptr, 0);
                if (!hb_buffer_allocation_successful(buffer.get())) {
                    return failure(ErrorCode::RenderingFailed, "cannot allocate a text buffer");
                }
                unsigned int count = 0;
                const hb_glyph_info_t* glyphs = hb_buffer_get_glyph_infos(buffer.get(), &count);
                const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buffer.get(), &count);
                std::int64_t advance = 0;
                for (unsigned int i = 0; i < count; ++i) {
                    if (glyphs[i].codepoint == 0) {
                        return failure(ErrorCode::RenderingFailed,
                                       detail::quotedName(faceName) + " has no glyph for " + describeCodePoint(codePointAt(line, glyphs[i].cluster)));
                    }
                    advance += positions[i].x_advance;
                }
                layout.width = std::max(layout.width, std::abs(static_cast<double>(advance)) / 64.0);

                if (newline == std::string_view::npos) {
                    break;
                }
                start = newline + 1;
            }
            return layout;
        }

#endif

    }  // namespace

    Result<Vector2d> Font::measureText(const std::string& text, const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        if (isStrokeFont(face)) {
            return failure(ErrorCode::InvalidArgument,
                           (face ? detail::quotedName(*face) : std::string("a font with no face")) + " is a stroke font; only outline fonts can be measured");
        }
        const auto positive = [](const std::optional<double>& value) {
            return value && std::isfinite(*value) && *value > 0.0;
        };
        if ((height && !positive(height)) || (width && !positive(width)) || (!height && !width)) {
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

        const bool wantBold = bold.value_or(false);
        const bool wantItalic = italic.value_or(false);
        std::optional<FaceLocation> location;
        for (const auto& path : fontPaths) {
            if ((location = findInPath(library.get(), path, *face, wantBold, wantItalic))) {
                break;
            }
        }
        if (!location && useSystemFonts) {
            location = findOnSystem(*face, wantBold, wantItalic);
        }
        if (!location) {
            return failure(ErrorCode::FontNotFound, "no font named " + detail::quotedName(*face) + " was found" +
                                                        (fontPaths.empty() ? "" : " in the font paths") +
                                                        (useSystemFonts ? (fontPaths.empty() ? " on the system" : " or on the system") : ""));
        }

        const auto layout = layOut(library.get(), *location, *face, text);
        if (!layout) {
            return std::unexpected(layout.error());
        }
        const double emHeight = height.value_or(width.value_or(0.0));
        const double emWidth = width.value_or(emHeight);
        const double scaleX = emWidth / layout->unitsPerEm;
        const double scaleY = emHeight / layout->unitsPerEm;
        const double pitch = layout->lineHeight * lineSpacing.value_or(1.0);
        const double lastBaseline = pitch * static_cast<double>(layout->lines - 1);
        return Vector2d{layout->width * scaleX, (layout->ascender + lastBaseline - layout->descender) * scaleY};
#else
        (void)fontPaths;
        (void)useSystemFonts;
        return failure(ErrorCode::RenderingFailed, "this build of kicad_rw has no font support");
#endif
    }

    Result<geometry::Box2d> Text::measure(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        const auto size = font.measureText(text, fontPaths, useSystemFonts);
        if (!size) {
            return std::unexpected(size.error());
        }
        const Justification justify = justification.value_or(Justification{});
        double left = -size->x() / 2.0;
        if (justify.horizontal == HorizontalJustification::Left) {
            left = 0.0;
        } else if (justify.horizontal == HorizontalJustification::Right) {
            left = -size->x();
        }
        double top = -size->y() / 2.0;
        if (justify.vertical == VerticalJustification::Top) {
            top = 0.0;
        } else if (justify.vertical == VerticalJustification::Bottom) {
            top = -size->y();
        }
        const geometry::Box2d box{{left, top}, {left + size->x(), top + size->y()}};
        Matrix3x3d matrix = placement.matrix();
        if (justify.mirror) {
            matrix = matrix * geometry::scaleMatrix(Vector2d{-1.0, 1.0});
        }
        return box.transformed(matrix);
    }

}  // namespace kicad
