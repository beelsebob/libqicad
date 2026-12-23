/// @file
/// The board's layer table: wildcards, finding layers by either name, their
/// display order, and what they hold.
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Layers.hpp"
#include "QiCad/Environment.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::Board;
    using qicad::board::KnownLayerContent;
    using qicad::board::LayerContent;
    using qicad::board::LayerDefinition;

    Board boardOf(const std::string& layers, const std::string& body = "") {
        auto board = Board::parse("(kicad_pcb (version 20260206) (layers " + layers + ") (net 0 \"\")" + body + ")");
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return Board{};
        }
        return std::move(*board);
    }

    const std::string technical =
        R"((9 "F.Adhes" user) (11 "B.Adhes" user) (13 "F.Paste" user) (15 "B.Paste" user) (5 "F.SilkS" user) (7 "B.SilkS" user)
           (1 "F.Mask" user) (3 "B.Mask" user) (25 "Edge.Cuts" user))";
    const std::string twoLayers = R"((0 "F.Cu" signal) (2 "B.Cu" signal) )" + technical;
    const std::string fourLayers = R"((0 "F.Cu" signal) (4 "In1.Cu" power "GND") (6 "In2.Cu" signal) (2 "B.Cu" signal) )" + technical;

    std::string names(const std::vector<LayerDefinition>& layers) {
        std::string out;
        for (const auto& layer : layers) {
            out += (out.empty() ? "" : " ") + layer.name;
        }
        return out;
    }

    /// The canonical name of the layer `name` finds, or `none`.
    std::string found(const Board& board, std::string_view name) {
        const auto layer = board.findLayer(name);
        return layer ? layer->name : "none";
    }

}  // namespace

TEST_CASE("Board layers: copper wildcards") {
    const Board two = boardOf(twoLayers);
    const Board four = boardOf(fourLayers);
    CHECK_EQ(names(two.layers({"*.Cu"})), std::string("F.Cu B.Cu"));
    CHECK_EQ(names(four.layers({"*.Cu"})), std::string("F.Cu In1.Cu In2.Cu B.Cu"));
    CHECK_EQ(names(two.layers({"F&B.Cu"})), std::string("F.Cu B.Cu"));
    CHECK_EQ(names(four.layers({"F&B.Cu"})), std::string("F.Cu B.Cu"));
    CHECK_EQ(names(two.copperLayers()), std::string("F.Cu B.Cu"));
    CHECK_EQ(names(four.copperLayers()), std::string("F.Cu In1.Cu In2.Cu B.Cu"));
}

TEST_CASE("Board layers: technical wildcards, with a side missing") {
    const Board both = boardOf(fourLayers);
    CHECK_EQ(names(both.layers({"*.Mask"})), std::string("F.Mask B.Mask"));
    CHECK_EQ(names(both.layers({"F&B.Mask"})), std::string("F.Mask B.Mask"));
    const Board some = boardOf(R"((0 "F.Cu" signal) (2 "B.Cu" signal) (3 "B.Mask" user) (13 "F.Paste" user) (7 "B.SilkS" user))");
    CHECK_EQ(names(some.layers({"*.Mask"})), std::string("B.Mask"));
    CHECK_EQ(names(some.layers({"F&B.Mask"})), std::string("B.Mask"));
    CHECK_EQ(names(some.layers({"*.Paste"})), std::string("F.Paste"));
    CHECK_EQ(names(some.layers({"*.SilkS"})), std::string("B.SilkS"));
    CHECK_EQ(names(some.layers({"*.Fab"})), std::string());
}

TEST_CASE("Board layers: lists of names") {
    const Board board = boardOf(fourLayers);
    CHECK_EQ(names(board.layers({"F.Cu", "*.Cu", "*.Mask"})), std::string("F.Cu In1.Cu In2.Cu B.Cu F.Mask B.Mask"));
    // Copper comes first and in stack order, whatever order it is asked for in.
    CHECK_EQ(names(board.layers({"B.Mask", "F.SilkS", "B.Cu", "In1.Cu", "B.Cu"})), std::string("In1.Cu B.Cu F.SilkS B.Mask"));
    CHECK_EQ(names(board.layers({"In3.Cu", "F.Cu", "Nonsense", ""})), std::string("F.Cu"));
    CHECK_EQ(names(board.layers(qicad::StringList{})), std::string());
    // Items name layers by their canonical names, not their display names.
    CHECK_EQ(names(board.layers({"GND"})), std::string());
    // Copper after other layers in the table.
    CHECK_EQ(names(boardOf(R"((1 "F.Mask" user) (0 "F.Cu" signal) (2 "B.Cu" signal))").layers({"*.Mask", "*.Cu"})), std::string("F.Cu B.Cu F.Mask"));
}

TEST_CASE("Board layers: found by canonical or display name") {
    const Board board = boardOf(
        R"((0 "F.Cu" signal "Top") (4 "In1.Cu" signal "B.Cu") (6 "In2.Cu" signal "In1.Cu") (2 "B.Cu" signal "Bottom") (1 "F.Mask" user ""))");
    CHECK_EQ(found(board, "F.Cu"), std::string("F.Cu"));
    CHECK_EQ(found(board, "Top"), std::string("F.Cu"));
    // Display names that are other layers' canonical names.
    CHECK_EQ(found(board, "B.Cu"), std::string("B.Cu"));
    CHECK_EQ(found(board, "Bottom"), std::string("B.Cu"));
    CHECK_EQ(found(board, "In1.Cu"), std::string("In1.Cu"));
    CHECK_EQ(found(board, "In2.Cu"), std::string("In2.Cu"));
    CHECK_EQ(found(board, "top"), std::string("none"));
    CHECK_EQ(found(board, "*.Cu"), std::string("none"));
    CHECK_EQ(found(board, ""), std::string("none"));

    std::string shown;
    for (const auto& layer : board.layers()) {
        shown += layer.shownName() + "|";
    }
    CHECK_EQ(shown, std::string("Top|B.Cu|In1.Cu|Bottom|F.Mask|"));
}

TEST_CASE("Board layers: display order") {
    const Board board = boardOf(
        R"((57 "User.10" user) (41 "User.2" user) (99 "Second.Odd" user) (98 "First.Odd" user) (33 "B.Fab" user) (35 "F.Fab" user)
           (31 "F.CrtYd" user) (29 "B.CrtYd" user) (27 "Margin" user) (25 "Edge.Cuts" user) (23 "Eco2.User" user) (21 "Eco1.User" user)
           (19 "Cmts.User" user) (17 "Dwgs.User" user) (3 "B.Mask" user) (1 "F.Mask" user) (7 "B.SilkS" user) (5 "F.SilkS" user)
           (15 "B.Paste" user) (13 "F.Paste" user) (11 "B.Adhes" user) (9 "F.Adhes" user) (0 "F.Cu" signal) (4 "In1.Cu" signal) (2 "B.Cu" signal))");
    const std::string expected =
        "F.Cu In1.Cu B.Cu F.Adhes B.Adhes F.Paste B.Paste F.SilkS B.SilkS F.Mask B.Mask Dwgs.User Cmts.User Eco1.User Eco2.User "
        "User.2 User.10 Edge.Cuts Margin F.CrtYd B.CrtYd F.Fab B.Fab Second.Odd First.Odd";
    CHECK_EQ(names(board.layersInDisplayOrder()), expected);
    CHECK_EQ(board.layersInDisplayOrder().size(), board.layers().size());
}

TEST_CASE("Board layers: what they hold") {
    const std::vector<std::pair<std::string, KnownLayerContent>> known = {
        {"F.Cu", KnownLayerContent::Copper},          {"In30.Cu", KnownLayerContent::Copper},       {"B.Cu", KnownLayerContent::Copper},
        {"F.Adhes", KnownLayerContent::Adhesive},     {"B.Paste", KnownLayerContent::SolderPaste},  {"F.SilkS", KnownLayerContent::SilkScreen},
        {"B.Mask", KnownLayerContent::SolderMask},    {"Dwgs.User", KnownLayerContent::UserDrawings}, {"Cmts.User", KnownLayerContent::UserComments},
        {"Eco1.User", KnownLayerContent::UserCustom}, {"Eco2.User", KnownLayerContent::UserCustom}, {"User.45", KnownLayerContent::UserCustom},
        {"Edge.Cuts", KnownLayerContent::EdgeCuts},   {"Margin", KnownLayerContent::Margin},        {"B.CrtYd", KnownLayerContent::Courtyards},
        {"F.Fab", KnownLayerContent::FabricationNotes}};
    for (const auto& [name, content] : known) {
        CHECK_EQ(name + std::to_string(int(qicad::board::layerContent(name).layerContent)), name + std::to_string(int(content)));
        CHECK_EQ(qicad::board::layerContent(name).otherLayerName, std::string());
    }
    for (const std::string name : {"Rescue", "User.", "User.1x", "User.-1", "X.Mask", "F.Masks", "User.99999999999", ""}) {
        CHECK((qicad::board::layerContent(name) == LayerContent{KnownLayerContent::Other, name}));
    }
    // By canonical name, whatever the layer is shown as.
    const Board board = boardOf(R"((0 "F.Cu" signal "F.Mask") (2 "B.Cu" signal))");
    CHECK(board.layers()[0].content() == KnownLayerContent::Copper);
}

TEST_CASE("Board layers: a pad's *.Paste opens the paste as the two names do") {
    const auto paste = [](const std::string& listed) {
        const Board board = boardOf(twoLayers, R"( (footprint "L:F" (layer "F.Cu") (at 10 10) (pad "1" smd rect (at 0 0) (size 1 2) (layers "F.Cu" )" + listed + ")))");
        std::string out;
        for (const char* layer : {"F.Paste", "B.Paste"}) {
            const auto shape = board.layerShape(layer, qicad::Environment{}, nullptr);
            out += shape ? std::to_string(shape->loops.size()) : "error";
        }
        return out;
    };
    CHECK_EQ(paste(R"("F.Paste" "B.Paste")"), std::string("11"));
    CHECK_EQ(paste(R"("*.Paste")"), std::string("11"));
    CHECK_EQ(paste(R"("F.Paste")"), std::string("10"));
}

TEST_CASE("Board layers: KiCad's defaults, for a board without a layer table") {
    auto board = Board::parse("(kicad_pcb (version 20260206) (generator \"pcbnew\") (generator_version \"10.0\"))");
    CHECK(board.has_value());
    CHECK(board->layers().empty());
    CHECK(board->transaction("Layers", [](qicad::Mutable<Board>& changing) { changing.setLayers(qicad::board::defaultLayers()); }).has_value());
    CHECK_EQ(names(board->copperLayers()), std::string("F.Cu B.Cu"));
    CHECK_EQ(board->layers().size(), std::size_t{24});
    for (const LayerDefinition& layer : board->layers()) {
        CHECK(layer.content() != KnownLayerContent::Other);
        CHECK_EQ(layer.type == qicad::board::LayerType::Signal, layer.content() == KnownLayerContent::Copper);
    }

    // Written, they read back the same.
    const auto text = board->serialize();
    CHECK(text.has_value());
    const auto read = Board::parse(*text);
    CHECK(read.has_value());
    CHECK(read->layers() == qicad::board::defaultLayers());
}
