/// @file
/// Internal: finding a document again after it has been moved.
#pragma once

#include <memory>
#include <utility>

namespace qicad::detail {

    /// A base of `Document`, which befriends it, for code called later to find the
    /// document by, wherever it has been moved to.  A copy is another document, so
    /// is not found.  All of them compare equal, as a place is no part of a value.
    template <class Document>
    class Located {
    protected:
        Located() = default;

        Located(const Located& /*other*/) noexcept {}

        Located(Located&& other) noexcept : _where(std::move(other._where)) { moved(); }

        Located& operator=(const Located&) = delete;

        Located& operator=(Located&& other) noexcept {
            if (this != &other) {
                lost();
                _where = std::move(other._where);
                moved();
            }
            return *this;
        }

        ~Located() { lost(); }

        /// Where the document is: null once it is destroyed or assigned to.  Only
        /// the document's own thread may look.
        [[nodiscard]] std::shared_ptr<Document*> location() {
            if (!_where) {
                _where = std::make_shared<Document*>(static_cast<Document*>(this));
            }
            return _where;
        }

        friend bool operator==(const Located& /*a*/, const Located& /*b*/) noexcept { return true; }

    private:
        void moved() noexcept {
            if (_where) {
                *_where = static_cast<Document*>(this);
            }
        }

        void lost() noexcept {
            if (_where) {
                *_where = nullptr;
            }
        }

        std::shared_ptr<Document*> _where;
    };

}  // namespace qicad::detail
