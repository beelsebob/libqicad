/// @file
/// A hierarchy whose page numbers follow neither its files nor its nesting, for
/// tests of the order sheets are taken in.
#pragma once

#include <filesystem>
#include <string>
#include <utility>

#include "QiCad/Environment.hpp"
#include "QiCad/Schematic.hpp"
#include "TestFramework.hpp"

namespace test {

    /// The root (page 5) places B (page 03) and then, above it on the sheet, A
    /// (page 3); B places N as page 1.  03 and 3 are one number but not one page, so
    /// neither is repaired.  The orders of its sheets are:
    ///  * in the files, depth first: /, /B/, /B/N/, /A/;
    ///  * walked by position: /, /A/, /B/, /B/N/;
    ///  * as plotted, 03 before 3: /, /B/, /B/N/, /A/;
    ///  * by page number: /B/N/, /B/, /A/, /.
    ///
    /// Each sheet has a resistor with its pin 1 on a local label X: R1 on N, R2
    /// on A, R3 on B and R4 on the root.  N and A each have an R9 too, its value
    /// `on N` or `on A`.  A rule area on the root covers B, giving it the component
    /// class Analog.  A and B differ on the bus alias PAIR, a bus of which is the
    /// root's first item.  The root has a hierarchical label, which nothing can
    /// connect, and a text showing R9's value.
    struct NumberedSheets {
        static constexpr const char* rootPath = "/a0000000-0000-4000-8000-000000000001";
        static inline const std::string pathA = std::string(rootPath) + "/b0000000-0000-4000-8000-00000000000a";
        static inline const std::string pathB = std::string(rootPath) + "/b0000000-0000-4000-8000-00000000000b";
        static inline const std::string pathN = pathB + "/b0000000-0000-4000-8000-00000000000c";

        std::filesystem::path directory;
        qicad::Schematic root;
        qicad::Environment environment;

        /// Its files are in a scratch directory named after `name`.  With B's
        /// page 3, as A's is, or empty, it is to be given page 2, so is before A.
        explicit NumberedSheets(const std::string& name, const std::string& pageOfB = "03")
            : directory(std::filesystem::temp_directory_path() / ("qicad_numbered_sheets_" + name)) {
            std::filesystem::remove_all(directory);
            std::filesystem::create_directories(directory);
            write("n", resistor("R1", 10, pathN) + labelled(10) + resistor("R9", 30, pathN, "on N"));
            write("a", resistor("R2", 10, pathA) + labelled(10) + resistor("R9", 30, pathA, "on A") + "(bus_alias \"PAIR\" (members \"P\" \"Q\"))");
            write("b", resistor("R3", 10, pathB) + labelled(10) + sheet('c', "N", "n", 100, pathB, "1") + "(bus_alias \"PAIR\" (members \"S\" \"T\"))");
            root = schematic("(bus (pts (xy 100 10) (xy 120 10)) (stroke (width 0) (type default)) " + uuid() + ")(label \"V{PAIR}\" (at 100 10 0) " + effects +
                             " " + uuid() + ")" + sheet('b', "B", "b", 140, rootPath, pageOfB) + sheet('a', "A", "a", 100, rootPath, "3") +
                             resistor("R4", 10, rootPath) + labelled(10) + "(hierarchical_label \"OUT\" (shape input) (at 150 10 0) " + effects + " " + uuid() +
                             ")(text \"R9 is ${R9:VALUE}\" (at 150 30 0) " + effects + " " + uuid() + ")" +
                             "(rule_area (polyline (pts (xy 45 135) (xy 75 135) (xy 75 155) (xy 45 155)) (stroke (width 0) (type dash)) (fill (type none)) " +
                             uuid() + "))(directive_label \"\" (at 45 140 0) (shape round) (length 2.54) " + effects + " " + uuid() +
                             property("Component Class", "Analog") + ")" + "(sheet_instances (path \"/\" (page \"5\")))");
            environment.projectPath = directory / "p.kicad_pro";
            environment = environment.forSchematic(root, (directory / "p.kicad_sch").string());
        }

        NumberedSheets(const NumberedSheets&) = delete;
        NumberedSheets& operator=(const NumberedSheets&) = delete;

        ~NumberedSheets() { std::filesystem::remove_all(directory); }

    private:
        static constexpr const char* effects = "(effects (font (size 1.27 1.27)))";
        int _nextId = 100000;

        std::string uuid() { return "(uuid \"e0000000-0000-4000-8000-000000" + std::to_string(_nextId++) + "\")"; }

        static std::string property(const std::string& name, const std::string& value) {
            return " (property \"" + name + "\" \"" + value + "\" (at 0 0 0) " + effects + ")";
        }

        /// A resistor at (10, y): its pin 1 at (7.46, y).
        std::string resistor(const std::string& reference, double y, const std::string& path, const std::string& value = "1k") {
            return "(symbol (lib_id \"L:R\") (at 10 " + std::to_string(y) +
                   " 0) (unit 1) (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) " + uuid() +
                   property("Reference", reference) + property("Value", value) + property("Footprint", "R:R_0603") + " (instances (project \"p\" (path \"" +
                   path + "\" (reference \"" + reference + "\") (unit 1)))))";
        }

        /// A local label X on pin 1 of the resistor at `y`.
        std::string labelled(double y) { return "(label \"X\" (at 7.46 " + std::to_string(y) + " 0) " + effects + " " + uuid() + ")"; }

        /// A sheet symbol at (50, y), its UUID ending in `id`.
        static std::string sheet(char id, const std::string& name, const std::string& file, double y, const std::string& parentPath, const std::string& page) {
            return "(sheet (at 50 " + std::to_string(y) + ") (size 20 10) (uuid \"b0000000-0000-4000-8000-00000000000" + id + "\")" +
                   property("Sheetname", name) + property("Sheetfile", file + ".kicad_sch") + " (instances (project \"p\" (path \"" + parentPath +
                   "\" (page \"" + page + "\")))))";
        }

        static qicad::Schematic schematic(const std::string& items) {
            const std::string pins = std::string("(pin passive line (at -2.54 0 0) (length 1) (name \"\" ") + effects + ") (number \"1\" " + effects +
                                     ")) (pin passive line (at 2.54 0 180) (length 1) (name \"\" " + effects + ") (number \"2\" " + effects + "))";
            auto parsed = qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"" + std::string(rootPath).substr(1) +
                                                  "\") (paper \"A4\") (lib_symbols (symbol \"L:R\" (exclude_from_sim no) (in_bom yes) (on_board yes)"
                                                  " (in_pos_files yes)" +
                                                  property("Reference", "R") + property("Value", "R") + " (symbol \"R_1_1\" " + pins + ")))" + items + ")");
            REQUIRE_OK(parsed);
            return std::move(*parsed);
        }

        void write(const std::string& file, const std::string& items) const { REQUIRE_OK(schematic(items).write(directory / (file + ".kicad_sch"))); }
    };

}  // namespace test
