/// @file
/// What every document has in common: its content, held read-only, changed
/// only through transactions that are recorded for undo and redo, and the
/// identifiers of the elements of its lists.
///
/// Each document class (Board, Schematic, ...) derives from Document over a
/// plain content struct (board::Content, schematic::Content, ...) and
/// specializes Mutable, whose named operations are the only way to change it.
/// A content struct is an ordinary value: readers fill one, other documents
/// embed one (a footprint in a board, a board in a design block), and a
/// document is made from one.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad {

    template <class D, class C>
    class Document;

    /// The only way to change a document D: see Document::transaction.  Each
    /// document specializes it with named operations.
    template <class D>
    class Mutable;

    namespace detail {

        template <class D>
        class MutableBase;

        /// Only Document::transaction can make one, so only it can make a Mutable.
        class TransactionKey {
            explicit TransactionKey() = default;

            template <class, class>
            friend class qicad::Document;
        };

        /// A value derived from a document's content, computed when first asked
        /// for and again once the content has changed (see Document::revision).
        /// It is not content: caches always compare equal.  Several threads
        /// may ask for it at once, as they may call a document's const
        /// members: one computes it while the others wait.
        template <class T>
        class Cache {
        public:
            Cache() = default;

            Cache(const Cache& other) {
                const std::scoped_lock lock(other._mutex);
                _value = other._value;
                _revision = other._revision;
            }

            Cache(Cache&& other) noexcept {
                const std::scoped_lock lock(other._mutex);
                _value = std::move(other._value);
                _revision = other._revision;
            }

            Cache& operator=(const Cache& other) {
                if (this != &other) {
                    const std::scoped_lock lock(_mutex, other._mutex);
                    _value = other._value;
                    _revision = other._revision;
                }
                return *this;
            }

            Cache& operator=(Cache&& other) noexcept {
                if (this != &other) {
                    const std::scoped_lock lock(_mutex, other._mutex);
                    _value = std::move(other._value);
                    _revision = other._revision;
                }
                return *this;
            }

            ~Cache() = default;

            template <class F>
            [[nodiscard]] const T& get(std::uint64_t revision, F&& compute) const {
                const std::scoped_lock lock(_mutex);
                if (!_value || _revision != revision) {
                    _value = std::invoke(std::forward<F>(compute));
                    _revision = revision;
                }
                return *_value;
            }

            friend bool operator==(const Cache&, const Cache&) noexcept { return true; }

        private:
            mutable std::mutex _mutex;
            mutable std::optional<T> _value;
            mutable std::uint64_t _revision = 0;
        };

    }  // namespace detail

    /// The base of a document D whose content is a C.
    template <class D, class C>
    class Document {
    public:
        /// The plain value the document holds.
        using Content = C;

        /// The content as it stands.
        [[nodiscard]] const C& content() const noexcept { return _content; }

        /// Change the document: `change` is called with a Mutable<D>, through
        /// which every change is made and recorded.  `name` describes the
        /// change for people (for an undo menu, say): undoName() and redoName()
        /// return it.  It may return nothing, or a
        /// Result<void>.  When it returns an error or throws, every change it
        /// made is undone and the error returned (or the exception rethrown);
        /// otherwise its changes become one step of undo history (none, if it
        /// changed nothing), and any steps that could have been redone are
        /// discarded.  The Mutable<D> must not be kept: it is destroyed when
        /// `change` returns.  References into the content stay valid as for a
        /// std::vector: those to list elements may be invalidated by adding or
        /// removing elements.
        template <class F>
        Result<void> transaction(std::string name, F&& change);

        /// Whether undo() has anything to undo.
        [[nodiscard]] bool canUndo() const noexcept { return _position > 0; }

        /// Whether redo() has anything to redo.
        [[nodiscard]] bool canRedo() const noexcept { return _position < _transactions.size(); }

        /// The name of the transaction undo() would undo, if any.
        [[nodiscard]] std::optional<std::string> undoName() const { return canUndo() ? std::optional(_transactions[_position - 1].name) : std::nullopt; }

        /// The name of the transaction redo() would redo, if any.
        [[nodiscard]] std::optional<std::string> redoName() const { return canRedo() ? std::optional(_transactions[_position].name) : std::nullopt; }

        /// Undo the last applied transaction; false when there is none.
        bool undo() {
            if (!canUndo()) {
                return false;
            }
            --_position;
            ++_revision;
            for (const auto& change : std::views::reverse(_transactions[_position].changes)) {
                change.unapply(*this);
            }
            return true;
        }

        /// Redo the last undone transaction; false when there is none.
        bool redo() {
            if (!canRedo()) {
                return false;
            }
            ++_revision;
            for (const auto& change : _transactions[_position].changes) {
                change.apply(*this);
            }
            ++_position;
            return true;
        }

        /// Whether the document is not at the point in its undo history where it
        /// was last read or saved: transactions since, or undo or redo away from
        /// it.  True for a document never read or saved, and once that point is
        /// discarded (by a transaction after undoing past it).
        [[nodiscard]] bool documentModificationState() const noexcept { return !_saved || *_saved != _position; }

        /// Undo or redo to the point where the document was last read or saved
        /// (redo can return from there).  Does nothing when there is no such
        /// point.
        void revert() {
            if (!_saved) {
                return;
            }
            while (_position > *_saved && undo()) {}
            while (_position < *_saved && redo()) {}
        }

        /// Documents are equal when their content is: history and identifiers
        /// are not compared.
        friend bool operator==(const Document& a, const Document& b) { return a._content == b._content; }

    protected:
        Document() = default;

        /// A document of `content`, with nothing to undo.
        explicit Document(C content) : _content(std::move(content)) {}

        /// Selects the constructor copying a document without its history.
        struct WithoutHistory {
            explicit WithoutHistory() = default;
        };

        /// A document with the content, identifiers and revision of `other`,
        /// but no undo history and no saved point.
        Document(const Document& other, WithoutHistory /*tag*/)
            : _content(other._content), _revision(other._revision), _fieldsChangedAt(other._fieldsChangedAt), _ids(other._ids) {}

        /// Lets a constructor finish `content`, before anything has read it.
        template <class F>
        void finishContent(F&& finish) {
            std::invoke(std::forward<F>(finish), _content);
        }

        /// Number the elements of `list` now, giving each its identifier (see
        /// Item::id).  Constructors call it for the lists that hold Items, whose
        /// elements must carry their identifiers from the start.
        template <class E>
        void numberItems(std::vector<E> C::* list) {
            const auto& all = ids(list);
            auto& elements = _content.*list;
            for (std::size_t i = 0; i < elements.size(); ++i) {
                detail::setItemId(elements[i], all[i]);
            }
        }

        /// Make the current point in the history the one the file holds (after a
        /// read or a successful write, both of which leave content unchanged).
        void markSaved() const noexcept { _saved = _position; }

        /// A number that changes whenever the content does (by a transaction,
        /// undo or redo), for caches of values derived from it.
        [[nodiscard]] std::uint64_t revision() const noexcept { return _revision; }

        /// The revision at which each element of `list` last changed, by index:
        /// 0 for one unchanged since its list was first numbered.  Undoing a
        /// change counts as changing it again, so an element later than a
        /// revision may be as it was then, but one no later is certainly so.
        template <class E>
        [[nodiscard]] const std::vector<std::uint64_t>& changesIn(std::vector<E> C::* list) const {
            (void)ids(list);
            return numbering(list).changedAt;
        }

        /// The revision at which an element of `list` was last changed, added
        /// or removed.
        template <class E>
        [[nodiscard]] std::uint64_t listChangedAt(std::vector<E> C::* list) const {
            (void)ids(list);
            return numbering(list).lastChange;
        }

        /// The revision at which anything of the content that is not a list
        /// last changed.
        [[nodiscard]] std::uint64_t fieldsChangedAt() const noexcept { return _fieldsChangedAt; }

        /// The identifier of each element of `list`, by index.
        template <class E>
        [[nodiscard]] const std::vector<ItemId>& idsOf(std::vector<E> C::* list) const {
            return ids(list);
        }

        /// The index in `list` of the element with this identifier, if any.
        template <class E>
        [[nodiscard]] std::optional<std::size_t> indexIn(std::vector<E> C::* list, ItemId id) const {
            const auto& all = ids(list);
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (all[i] == id) {
                    return i;
                }
            }
            return std::nullopt;
        }

        /// The element of `list` with this identifier, or nullptr.
        template <class E>
        [[nodiscard]] const E* findIn(std::vector<E> C::* list, ItemId id) const {
            const auto index = indexIn(list, id);
            return index ? &(_content.*list)[*index] : nullptr;
        }

        /// The identifier of the element of `list` whose own UUID is `uuid`.
        /// Elements without one are never found.  Fails with
        /// ErrorCode::InvalidArgument when no element has it, and
        /// ErrorCode::DuplicateEntry when more than one does, rather than pick one.
        template <class E>
        [[nodiscard]] Result<ItemId> findByUuidIn(std::vector<E> C::* list, const Uuid& uuid) const {
            const auto& elements = _content.*list;
            const auto& all = ids(list);
            std::optional<ItemId> found;
            for (std::size_t i = 0; i < elements.size(); ++i) {
                const Uuid* own = detail::uuidOf(elements[i]);
                if (own == nullptr || *own != uuid) {
                    continue;
                }
                if (found) {
                    return std::unexpected(Error{ErrorCode::DuplicateEntry, "more than one element has the uuid \"" + uuid.str() + "\""});
                }
                found = all[i];
            }
            if (!found) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, "no element has the uuid \"" + uuid.str() + "\""});
            }
            return *found;
        }

    private:
        /// One recorded change, and how to undo it.
        struct Change {
            std::function<void(Document&)> apply;
            std::function<void(Document&)> unapply;
        };

        /// The identifiers of `list`, giving identifiers to elements that have
        /// none (those in the content the document was made from).  Elements are
        /// only ever added outside a transaction at the end, before any change.
        template <class E>
        std::vector<ItemId>& ids(std::vector<E> C::* list) const {
            auto& all = numbering(list);
            const auto& elements = _content.*list;
            while (all.ids.size() < elements.size()) {
                all.ids.push_back(ItemId{all.next++});
                all.changedAt.push_back(0);
            }
            return all.ids;
        }

        /// The identifiers of one list, and the next one to give.
        struct Numbering {
            std::vector<ItemId> ids;
            /// The revision at which each element last changed (see changesIn()).
            std::vector<std::uint64_t> changedAt;
            std::uint64_t next = 1;
            /// The revision at which the list last changed (see listChangedAt()).
            std::uint64_t lastChange = 0;
        };

        template <class E>
        Numbering& numbering(std::vector<E> C::* list) const {
            const auto& elements = _content.*list;
            const std::ptrdiff_t offset = reinterpret_cast<const char*>(&elements) - reinterpret_cast<const char*>(&_content);
            // A list already numbered is only looked up, so that threads
            // reading a document numbered beforehand change nothing here.
            if (const auto found = _ids.find(offset); found != _ids.end()) {
                return found->second;
            }
            return _ids[offset];
        }

        /// A new identifier for `list`, after numbering the elements already there.
        template <class E>
        ItemId newId(std::vector<E> C::* list) const {
            (void)ids(list);
            return ItemId{numbering(list).next++};
        }

        /// One transaction: its name, and its changes in the order they were made.
        struct Step {
            std::string name;
            std::vector<Change> changes;
        };

        void commit(std::string name, std::vector<Change> changes) {
            if (changes.empty()) {
                return;
            }
            _transactions.resize(_position);
            if (_saved && *_saved > _position) {
                _saved.reset();  // that point can no longer be reached
            }
            _transactions.push_back(Step{std::move(name), std::move(changes)});
            ++_position;
        }

        C _content;
        /// The transactions, in the order they were made.
        std::vector<Step> _transactions;
        /// How many of `_transactions` are applied; the rest can be redone.
        std::size_t _position = 0;
        /// Advanced by every change to the content; never reused.
        std::uint64_t _revision = 0;
        /// The revision at which a member that is not a list last changed.
        std::uint64_t _fieldsChangedAt = 0;
        /// The position at the last read or save, if any.
        mutable std::optional<std::size_t> _saved;
        /// Element identifiers, by the list's offset in the content.
        mutable std::map<std::ptrdiff_t, Numbering> _ids;

        friend class detail::MutableBase<D>;
    };

    namespace detail {

        /// What every Mutable<D> does: records each change it makes to the
        /// document.  A Mutable<D> names these operations for D's fields and
        /// lists.  Changes are undone strictly in reverse order, so an index
        /// recorded with a change still identifies the same position when the
        /// change is undone or redone.
        template <class D>
        class MutableBase {
        public:
            using Content = typename D::Content;

            /// Made only by Document::transaction (see TransactionKey).
            MutableBase(D& document, TransactionKey /*key*/) noexcept : _document(&document) {}

            MutableBase(const MutableBase&) = delete;
            MutableBase& operator=(const MutableBase&) = delete;
            ~MutableBase() = default;

            /// The document as changed so far.  Only valid during the transaction.
            [[nodiscard]] const D& document() const noexcept { return *_document; }

        protected:
            using Base = Document<D, Content>;

            template <class V>
            void set(V Content::* field, V value) {
                record(
                    {[field, value = std::move(value)](Base& d) {
                         d._content.*field = value;
                         d._fieldsChangedAt = d._revision;
                     },
                     [field, before = base()._content.*field](Base& d) {
                         d._content.*field = before;
                         d._fieldsChangedAt = d._revision;
                     }});
            }

            /// Replacing a whole list gives every element a new identifier.
            template <class E>
            void set(std::vector<E> Content::* list, std::vector<E> value) {
                std::vector<ItemId> after;
                after.reserve(value.size());
                for (auto& element : value) {
                    after.push_back(base().newId(list));
                    setItemId(element, after.back());
                }
                record(
                    {[list, value = std::move(value), after = std::move(after)](Base& d) {
                         auto& ids = d.ids(list);
                         d._content.*list = value;
                         ids = after;
                         changedAll(d, list);
                     },
                     [list, before = base()._content.*list, beforeIds = base().ids(list)](Base& d) {
                         auto& ids = d.ids(list);
                         d._content.*list = before;
                         ids = beforeIds;
                         changedAll(d, list);
                     }});
            }

            template <class E>
            ItemId add(std::vector<E> Content::* list, E element) {
                return *insert(list, (base()._content.*list).size(), std::move(element));  // at the end: in range
            }

            template <class E>
            Result<ItemId> insert(std::vector<E> Content::* list, std::size_t index, E element) {
                if (index > (base()._content.*list).size()) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, "index " + std::to_string(index) + " is past the end of the list"});
                }
                const ItemId id = base().newId(list);
                setItemId(element, id);
                record(
                    {[list, index, element = std::move(element), id](Base& d) { insertAt(d, list, index, element, id); },
                     [list, index](Base& d) { eraseAt(d, list, index); }});
                return id;
            }

            template <class E>
            Result<void> remove(std::vector<E> Content::* list, ItemId id) {
                const auto index = base().indexIn(list, id);
                if (!index) {
                    return std::unexpected(noElement(id));
                }
                record(
                    {[list, index = *index](Base& d) { eraseAt(d, list, index); },
                     [list, index = *index, element = (base()._content.*list)[*index], id](Base& d) { insertAt(d, list, index, element, id); }});
                return {};
            }

            template <class E>
            Result<void> remove(std::vector<E> Content::* list, const Uuid& uuid) {
                const auto id = base().findByUuidIn(list, uuid);
                if (!id) {
                    return std::unexpected(id.error());
                }
                return remove(list, *id);
            }

            template <class E>
            Result<void> replace(std::vector<E> Content::* list, ItemId id, E element) {
                const auto index = base().indexIn(list, id);
                if (!index) {
                    return std::unexpected(noElement(id));
                }
                setItemId(element, id);
                record(
                    {[list, index = *index, element = std::move(element)](Base& d) {
                         (d._content.*list)[index] = element;
                         changedAt(d, list, index);
                     },
                     [list, index = *index, before = (base()._content.*list)[*index]](Base& d) {
                         (d._content.*list)[index] = before;
                         changedAt(d, list, index);
                     }});
                return {};
            }

            template <class E>
            Result<void> replace(std::vector<E> Content::* list, const Uuid& uuid, E element) {
                const auto id = base().findByUuidIn(list, uuid);
                if (!id) {
                    return std::unexpected(id.error());
                }
                return replace(list, *id, std::move(element));
            }

            /// The element of `list` with identifier `id`, which must exist.
            template <class E>
            [[nodiscard]] const E& element(std::vector<E> Content::* list, ItemId id) const {
                const Base& d = *_document;
                return (d._content.*list)[*d.indexIn(list, id)];
            }

        private:
            [[nodiscard]] Base& base() noexcept { return *_document; }

            void record(typename Base::Change change) {
                ++base()._revision;
                change.apply(base());
                _changes.push_back(std::move(change));
            }

            void rollback() {
                ++base()._revision;
                for (const auto& change : std::views::reverse(_changes)) {
                    change.unapply(base());
                }
                _changes.clear();
            }

            template <class E>
            static void insertAt(Base& d, std::vector<E> Content::* list, std::size_t index, const E& element, ItemId id) {
                auto& ids = d.ids(list);
                auto& numbering = d.numbering(list);
                const auto offset = static_cast<std::ptrdiff_t>(index);
                (d._content.*list).insert((d._content.*list).begin() + offset, element);
                ids.insert(ids.begin() + offset, id);
                numbering.changedAt.insert(numbering.changedAt.begin() + offset, d._revision);
                numbering.lastChange = d._revision;
            }

            template <class E>
            static void eraseAt(Base& d, std::vector<E> Content::* list, std::size_t index) {
                auto& ids = d.ids(list);
                auto& numbering = d.numbering(list);
                const auto offset = static_cast<std::ptrdiff_t>(index);
                (d._content.*list).erase((d._content.*list).begin() + offset);
                ids.erase(ids.begin() + offset);
                numbering.changedAt.erase(numbering.changedAt.begin() + offset);
                numbering.lastChange = d._revision;
            }

            template <class E>
            static void changedAt(Base& d, std::vector<E> Content::* list, std::size_t index) {
                auto& numbering = d.numbering(list);
                numbering.changedAt[index] = d._revision;
                numbering.lastChange = d._revision;
            }

            template <class E>
            static void changedAll(Base& d, std::vector<E> Content::* list) {
                auto& numbering = d.numbering(list);
                numbering.changedAt.assign(numbering.ids.size(), d._revision);
                numbering.lastChange = d._revision;
            }

            static Error noElement(ItemId id) { return Error{ErrorCode::InvalidArgument, "no element has the identifier " + std::to_string(id.value)}; }

            D* _document;
            std::vector<typename Base::Change> _changes;

            friend class Document<D, Content>;
        };

    }  // namespace detail

    template <class D, class C>
    template <class F>
    Result<void> Document<D, C>::transaction(std::string name, F&& change) {
        Mutable<D> m(static_cast<D&>(*this), detail::TransactionKey{});
        detail::MutableBase<D>& recorder = m;
        Result<void> outcome;
        try {
            if constexpr (std::is_void_v<std::invoke_result_t<F, Mutable<D>&>>) {
                std::invoke(std::forward<F>(change), m);
            } else {
                outcome = std::invoke(std::forward<F>(change), m);
            }
        } catch (...) {
            recorder.rollback();
            throw;
        }
        if (!outcome) {
            recorder.rollback();
        } else {
            commit(std::move(name), std::move(recorder._changes));
        }
        return outcome;
    }

}  // namespace qicad
