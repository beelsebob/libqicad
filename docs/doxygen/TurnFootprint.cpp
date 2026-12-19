/// @file
/// The example that the front page of the public API explains, a piece at a time.
/// Its pieces are between the marks in brackets.
#include <cstdlib>
#include <optional>
#include <print>
#include <vector>

#include <QiCad/KiCad.hpp>

using namespace qicad;

int main() {
    //! [read]
    // Read the board.
    Result<Board> board = Board::read("board.kicad_pcb");
    if (!board) {
        std::println(stderr, "Cannot read the board: {}", board.error().message);
        return EXIT_FAILURE;
    }
    //! [read]

    //! [find]
    // Find U12.
    const std::vector<const board::FootprintInstanceItem*> found = board->footprints("U12", Environment{});
    if (found.size() != 1) {
        std::println(stderr, "Expected one U12, but the board has {}", found.size());
        return EXIT_FAILURE;
    }
    //! [find]

    //! [turn]
    // Turn a copy of it.
    board::FootprintInstanceItem turned = *found.front();
    geo::RigidTransform position = turned.position();
    position.angle += geo::Angled::degrees(90);
    turned.setPosition(position);
    //! [turn]

    //! [replace]
    // Put the copy in its place.
    const Result<void> changed = board->transaction("Turn U12", [&](Mutable<Board>& change) {
        return change.replaceItem(turned.id, turned);
    });
    if (!changed) {
        std::println(stderr, "Cannot turn U12: {}", changed.error().message);
        return EXIT_FAILURE;
    }
    //! [replace]

    //! [refill]
    // Refill the zones, under the project's settings and custom rules.
    const Result<ProjectContext> context = ProjectContext::open("board.kicad_pcb", {.board = false});
    if (!context) {
        std::println(stderr, "Cannot read the project: {}", context.error().message);
        return EXIT_FAILURE;
    }
    board->setStandardInputs(*context);
    if (const auto fills = board->runJob<board::JobKind::ZoneFill>(); !fills) {
        std::println(stderr, "Cannot refill the zones: {}", fills.error().message);
        return EXIT_FAILURE;
    }
    //! [refill]

    //! [save]
    // Save the board.
    const Result<void> written = board->write("board.kicad_pcb");
    if (!written) {
        std::println(stderr, "Cannot save the board: {}", written.error().message);
        return EXIT_FAILURE;
    }
    //! [save]

    return EXIT_SUCCESS;
}
