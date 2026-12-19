/// @file
/// What starting a board's or a schematic's job gives, to ask for its result by.
#pragma once

#include <cstdint>

namespace qicad {

    class Board;
    class Schematic;

    /// A job of kind `Kind`, a board::JobKind or a schematic::JobKind, that a
    /// document was asked for (see Board::startJob()).  It is good for as long as
    /// the document is, wherever that is moved to, but not for a copy of it.
    template <auto Kind>
    class JobToken {
    public:
        /// A token for no document's job.
        JobToken() = default;

    private:
        friend class Board;
        friend class Schematic;

        explicit JobToken(std::uint64_t jobs) noexcept : _jobs(jobs) {}

        /// Which document's jobs it is one of; 0 for none.
        std::uint64_t _jobs = 0;
    };

}  // namespace qicad
