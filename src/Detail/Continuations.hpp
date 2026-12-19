/// @file
/// Internal: calling what waits for a document's jobs.
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace qicad::detail {

    /// What waits for one job of a `Document`.  Asked on the document's thread, it
    /// returns what to call if the job has finished, when it must not be asked
    /// again, and null if not, having seen that the job is running.
    template <class Document>
    using Waiting = std::function<std::function<void()>(Document&)>;

    /// Calls all that waits for a job that has finished, on the thread of the
    /// document at `where`, `waitingFor(document)` being the list of what waits.
    /// What is called may do anything to the document, even destroy it.
    template <class Document, class WaitingFor>
    void callFinished(const std::shared_ptr<Document*>& where, const WaitingFor& waitingFor) {
        for (std::size_t i = 0; *where != nullptr;) {
            std::vector<Waiting<Document>>& waiting = waitingFor(**where);
            if (i >= waiting.size()) {
                return;
            }
            if (const auto call = waiting[i](**where)) {
                waiting.erase(waiting.begin() + static_cast<std::ptrdiff_t>(i));
                call();
                // Anything may have changed.
                i = 0;
            } else {
                ++i;
            }
        }
    }

}  // namespace qicad::detail
