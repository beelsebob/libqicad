/// @file
/// A worksheet drawn onto a page as painting operations, shared by every
/// document drawn on paper (boards now, schematics next): its lines,
/// rectangles, polygons, text (with the page's text variables) and bitmaps,
/// each repeated copy resolved against the page's corners.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Detail/Drawing.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Worksheet.hpp"

namespace qicad::detail {

    /// The size, in millimetres (width in x), of the paper `setup` names: A4
    /// landscape when there is none.
    ///
    /// The format documents name the sizes but not their dimensions, so these
    /// are this library's: the ISO 216 sizes `A5` to `A0`, the ANSI sizes `A`
    /// to `E`, and `USLetter`, `USLegal` and `USLedger`, each landscape
    /// (its longer side across) unless `portrait`; a `User` size as stored,
    /// its sides swapped when `portrait` and it is wider than tall.  Fails with
    /// ErrorCode::InvalidValue for any other name or a size that is not
    /// positive.
    [[nodiscard]] Result<Vector2d> paperSize(const std::optional<PageSetup>& setup);

    /// The name of the paper `setup` names, for `${PAPER}`: its stored name
    /// (`User` for a custom size), `A4` when there is none.
    [[nodiscard]] std::string paperName(const std::optional<PageSetup>& setup);

    /// `text` with its last number or letter moved on by `step`, as a
    /// repeated worksheet text's `incrlabel` moves it for each copy.  The
    /// format leaves the details open, so this library's convention: a final
    /// run of ASCII digits is a decimal number and `step` is added to it (it
    /// may go negative); a final ASCII letter is moved `step` places through
    /// the alphabet, keeping its case, and left as it is when that would run
    /// past `A`/`a` or `Z`/`z`.  Other text is left as it is.
    [[nodiscard]] std::string incrementLabel(std::string_view text, std::int64_t step);

    /// One page to draw a worksheet on.
    struct WorksheetPage {
        /// The paper's size in millimetres; drawing coordinates are the
        /// paper's millimetres, from its top-left corner, y down.
        Vector2d size;
        /// From 1, for `page1only` and `notonpage1`.
        std::int64_t number = 1;
        /// The page's text, its text variables expanded.
        std::function<std::string(std::string_view)> expand;
        /// The narrowest pen lines, polygon outlines and text with a pen
        /// width of their own are drawn with (a schematic's default line
        /// thickness); 0 for none.
        double minimumPen = 0.0;
    };

    /// The font worksheet text `text` is set in under `setup` on a page whose
    /// narrowest pen is `minimumPen` (see WorksheetPage): the setup's text
    /// size and line width standing in for those it lacks, its pen no
    /// narrower than `minimumPen`.  Before any `maxlen` or `maxheight`
    /// narrows it to fit (see WorksheetPainter::draw()).
    [[nodiscard]] Font worksheetTextFont(const worksheet::TextItem& text, const worksheet::Setup& setup, double minimumPen);

    /// One copy of a worksheet's text as it is placed on a page, before its
    /// text variables are expanded.
    struct WorksheetText {
        /// The text item's index in the worksheet's `items`.
        std::size_t item = 0;
        /// Which copy of it (0 the first).
        std::int64_t copy = 0;
        /// Its text, its `incrlabel` step applied (incrementLabel()).
        std::string text;
        /// Where it is, in the paper's millimetres from its top-left corner.
        Point2d position;
    };

    /// The texts of `worksheet` on page `number` (from 1) of paper `size`, in
    /// its item order: every copy that WorksheetPainter::draw() draws, with
    /// the items whose page option excludes the page left out.
    [[nodiscard]] std::vector<WorksheetText> worksheetTexts(const worksheet::Content& worksheet, const Vector2d& size, std::int64_t number);

    /// Draws one worksheet onto pages, its bitmaps in a shared ImageSet.
    class WorksheetPainter {
    public:
        /// `worksheet` drawn in `lines`'s colour, and at its stroke width
        /// where the worksheet gives none, with the fonts of `environment`,
        /// its bitmaps added to `images`.  The worksheet, environment and
        /// images must outlive the painter.
        WorksheetPainter(const worksheet::Content& worksheet, const ItemStyle& lines, const Environment& environment, ImageSet& images);

        /// The operations that draw the worksheet on `page`, in its item
        /// order, every repeated copy that is drawn (the first always, the
        /// others when their positions lie in the usable page), leaving out
        /// items whose page option excludes the page:
        ///
        ///  * lines and rectangles stroked at their own width, else the
        ///    setup's, else (when that is 0) the style's;
        ///  * polygons filled, and stroked when they have a positive width;
        ///  * text expanded by `page.expand` after its `incrlabel` step
        ///    (incrementLabel(), the copy's index times the step), in its own
        ///    colour if it has one, the setup text size and line width
        ///    standing in for those it lacks, left and vertically centred when
        ///    unjustified, shown as written (no markup); when its expanded
        ///    width or height passes a nonzero `maxlen` or `maxheight` its
        ///    font is narrowed or shortened, that dimension alone, to fit;
        ///    drawn as filled glyphs with its searchable lines over them;
        ///  * bitmaps added to the painter's ImageSet and placed as
        ///    placedImage() places them, centred on their position, scaled
        ///    by their scale.
        ///
        /// Fails with the text's errors (qicad::Text::brep), and with
        /// ErrorCode::InvalidValue for a bitmap that cannot be decoded.
        [[nodiscard]] Result<std::vector<DrawnPage::Operation>> draw(const WorksheetPage& page);

    private:
        const worksheet::Content& _worksheet;
        ItemStyle _lines;
        const Environment& _environment;
        ImageSet& _images;
    };

}  // namespace qicad::detail
