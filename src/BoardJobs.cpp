/// @file
/// A Board's jobs, and its zones' fills, which the ZoneFill job makes.
#include "Detail/BoardJobs.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/Continuations.hpp"
#include "Detail/EventLoop.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/ZoneIterator.hpp"

namespace qicad {

    namespace detail {

        namespace {

            /// Whether text would show the same under both, as far as can be told.
            /// Resolvers cannot be compared, so they count as differing.
            bool sameEnvironment(const Environment& a, const Environment& b) {
                return a.textResolvers.empty() && b.textResolvers.empty() && a.fontPaths == b.fontPaths && a.useSystemFonts == b.useSystemFonts &&
                       a.stylesheet == b.stylesheet && a.textVariables == b.textVariables && a.projectPath == b.projectPath && a.boardPath == b.boardPath &&
                       a.variant == b.variant && a.textVariableDepth == b.textVariableDepth && a.expandEnvironmentVariables == b.expandEnvironmentVariables &&
                       a.environmentVariables == b.environmentVariables && a.useProcessEnvironment == b.useProcessEnvironment;
            }

            template <class T>
            bool samePointee(const T* a, const T* b) {
                return a == b || (a && b && *a == *b);
            }

            /// `inputs` on its own: the environment showing text as stored, using its
            /// own copy of the project and its own cache.
            std::shared_ptr<const JobInputs> copiedInputs(const Environment& environment, const CustomRules* rules, const std::set<drc::KiCadQuirk>& kicadQuirks = {}) {
                auto inputs = std::make_shared<JobInputs>();
                inputs->kicadQuirks = kicadQuirks;
                inputs->environment = environment;
                inputs->project = environment.project ? std::make_shared<const Project>(*environment.project) : nullptr;
                inputs->rules = rules ? std::make_shared<const CustomRules>(*rules) : nullptr;
                inputs->environment.project = inputs->project.get();
                inputs->environment.board = nullptr;
                inputs->environment.schematicCache = SchematicCache::emptyLike(environment.schematicCache);
                return inputs;
            }

            const board::ZoneFills& noFills() {
                static const board::ZoneFills none;
                return none;
            }

        }  // namespace

        std::shared_ptr<const Board> BoardAccess::copyForJob(const Board& board) {
            // Numbered here, so that reading them on other threads changes nothing.
            (void)board.itemIds();
            (void)board.idsOf(&board::Content::layers);
            (void)board.idsOf(&board::Content::properties);
            (void)board.idsOf(&board::Content::embeddedFiles);
            (void)board.idsOf(&board::Content::leadingComments);
            (void)board.idsOf(&board::Content::trailingComments);
            return std::shared_ptr<const Board>(new Board(board, Board::ForJob{}));
        }

        bool BoardAccess::contentChangedSince(const Board& board, std::uint64_t revision) {
            return otherThanItemsChangedSince(board, revision) || board.listChangedAt(&board::Content::items) > revision;
        }

        bool BoardAccess::otherThanItemsChangedSince(const Board& board, std::uint64_t revision) {
            return board.fieldsChangedAt() > revision || board.listChangedAt(&board::Content::layers) > revision || board.listChangedAt(&board::Content::properties) > revision ||
                   board.listChangedAt(&board::Content::embeddedFiles) > revision;
        }

        std::shared_ptr<const board::ZoneFills> BoardAccess::latestFills(const Board& board) {
            const BoardJobs* jobs = board._jobs.get();
            return jobs ? jobs->latestFills() : std::make_shared<const board::ZoneFills>();
        }

        std::shared_ptr<const FilledZones> BoardAccess::lastFill(const Board& board) {
            const BoardJobs* jobs = board._jobs.get();
            return jobs ? jobs->engine.slot<board::JobKind::ZoneFill>().value : nullptr;
        }

        std::shared_ptr<const CheckedRules> BoardAccess::lastCheck(const Board& board) {
            const BoardJobs* jobs = board._jobs.get();
            return jobs ? jobs->engine.slot<board::JobKind::DesignRules>().value : nullptr;
        }

        BoardJobs::BoardJobs() = default;

        void BoardJobs::copyFrom(const BoardJobs& other) {
            engine.copyResults(other.engine);
            savedFills = other.savedFills;
            _inputs = other._inputs;
            _generation = other._generation;
        }

        void BoardJobs::setInputs(const Environment& environment, const CustomRules* rules, const std::set<drc::KiCadQuirk>& kicadQuirks) {
            if (_inputs && sameEnvironment(_inputs->environment, environment) && samePointee(_inputs->project.get(), environment.project) &&
                samePointee(_inputs->rules.get(), rules) && _inputs->kicadQuirks == kicadQuirks) {
                return;
            }
            _inputs = copiedInputs(environment, rules, kicadQuirks);
            ++_generation;
        }

        void BoardJobs::pump(const Board& board) {
            const JobTag now = tagOf(board);
            engine.commit(now);
            if (engine.wantsFresh<board::JobKind::Snapshot>()) {
                if (!_inputs) {
                    _inputs = copiedInputs(Environment{}, nullptr);
                }
                engine.store<board::JobKind::Snapshot>(now, std::make_shared<const BoardSnapshot>(BoardSnapshot{BoardAccess::copyForJob(board), _inputs}));
            }
            engine.startReady();
        }

        std::shared_ptr<const board::ZoneFills> BoardJobs::latestFills() const {
            const auto& held = engine.slot<board::JobKind::ZoneFill>().value;
            return held ? std::shared_ptr<const board::ZoneFills>(held, &held->fills) : std::make_shared<const board::ZoneFills>();
        }

        void BoardJobs::setFills(board::ZoneFills fills) {
            engine.store<board::JobKind::ZoneFill>(std::nullopt, std::make_shared<const FilledZones>(FilledZones{std::move(fills), nullptr, {}}));
        }

        Result<board::SpatialIndex> JobTraits<board::JobKind::SpatialIndex>::run(const JobRun<board::SpatialIndex>& job, const BoardSnapshot& snapshot, const ShownText& shown) {
            // Only under the same inputs is what it found still what it would find.
            const bool sameInputs = job.previous && job.previousTag && job.previousTag->inputs == job.tag.inputs;
            return board::SpatialIndex(sameInputs ? job.previous : nullptr, *snapshot.board, snapshot.inputs->environment, shown);
        }

        Result<BoardClearances> JobTraits<board::JobKind::Clearances>::run(const JobRun<BoardClearances>& /*job*/, const BoardSnapshot& snapshot) {
            return BoardClearances{std::make_shared<const BoardSnapshot>(snapshot),
                                   ClearanceResolver(*snapshot.board, snapshot.inputs->environment, snapshot.inputs->rules.get())};
        }

        BoardJobsHolder::BoardJobsHolder() noexcept = default;

        BoardJobsHolder::BoardJobsHolder(const BoardJobsHolder& other) {
            if (other._jobs) {
                _jobs = std::make_unique<BoardJobs>();
                _jobs->copyFrom(*other._jobs);
            }
        }

        BoardJobsHolder::BoardJobsHolder(BoardJobsHolder&& other) noexcept = default;
        BoardJobsHolder& BoardJobsHolder::operator=(BoardJobsHolder&& other) noexcept = default;
        BoardJobsHolder::~BoardJobsHolder() = default;

        BoardJobs& BoardJobsHolder::ensure() {
            if (!_jobs) {
                _jobs = std::make_unique<BoardJobs>();
            }
            return *_jobs;
        }

    }  // namespace detail

    Board::Board(board::Content content) : Document(std::move(content)) {
        numberItems(&board::Content::items);
        const std::vector<ItemId>& ids = itemIds();
        board::ZoneFills fills;
        std::size_t stored = 0;
        finishContent([&](board::Content& held) {
            const auto take = [&](board::StoredZoneFill& fill, ItemId item, std::optional<std::size_t> child) {
                fills.set(item, child, {fill.filled, std::move(fill.polygons)});
                ++stored;
            };
            for (auto& fill : held.zoneFills) {
                if (fill.item < held.items.size() && qicad::holdsAlternative<board::ZoneItem>(held.items[fill.item])) {
                    take(fill, ids[fill.item], std::nullopt);
                }
            }
            held.zoneFills.clear();
            for (std::size_t i = 0; i < held.items.size(); ++i) {
                if (auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&held.items[i])) {
                    footprint->adoptChildren();
                    for (auto& fill : footprint->footprint.zoneFills) {
                        if (fill.item < footprint->footprint.items.size() && qicad::holdsAlternative<board::ZoneItem>(footprint->footprint.items[fill.item])) {
                            take(fill, ids[i], fill.item);
                        }
                    }
                    footprint->footprint.zoneFills.clear();
                }
            }
        });
        if (stored > 0) {
            _jobs.ensure().setFills(std::move(fills));
        }
    }

    Board::Board(const Board& other, ForJob /*tag*/) : Document(other, Document::WithoutHistory{}), _forJob(true) {}

    void Board::markSaved() const {
        Document::markSaved();
        if (auto* jobs = _jobs.get()) {
            jobs->savedFills = jobs->latestFills();
        }
    }

    bool Board::documentModificationState() const {
        if (Document::documentModificationState()) {
            return true;
        }
        const auto* jobs = _jobs.get();
        if (!jobs) {
            return false;
        }
        const auto latest = jobs->latestFills();
        return jobs->savedFills ? (latest != jobs->savedFills && *latest != *jobs->savedFills) : latest->size() > 0;
    }

    bool operator==(const Board& a, const Board& b) {
        using Base = Document<Board, board::Content>;
        if (!(static_cast<const Base&>(a) == static_cast<const Base&>(b))) {
            return false;
        }
        // The same items, in the same places, though perhaps not by the same identifiers.
        const auto& idsA = a.itemIds();
        const auto& idsB = b.itemIds();
        static const board::ZoneFills::Zone none;
        for (auto zone = a.zones(); zone != ZoneIterator(); ++zone) {
            const auto* fillA = a.zoneFills().find(idsA[zone.itemIndex()], zone.childIndex());
            const auto* fillB = b.zoneFills().find(idsB[zone.itemIndex()], zone.childIndex());
            if (fillA != fillB && !((fillA ? *fillA : none) == (fillB ? *fillB : none))) {
                return false;
            }
        }
        return true;
    }

    const board::ZoneFills& Board::zoneFills() const noexcept {
        if (const auto* jobs = _jobs.get()) {
            if (const auto& held = jobs->engine.slot<board::JobKind::ZoneFill>().value) {
                return held->fills;
            }
        }
        return detail::noFills();
    }

    std::optional<std::pair<ItemId, std::optional<std::size_t>>> Board::whereIs(const board::ZoneItem& zone) const {
        for (auto it = zones(); it != ZoneIterator(); ++it) {
            if (&*it == &zone) {
                return std::pair{itemIds()[it.itemIndex()], it.childIndex()};
            }
        }
        return std::nullopt;
    }

    const std::vector<board::FilledPolygon>& Board::filledPolygons(const board::ZoneItem& zone) const {
        static const std::vector<board::FilledPolygon> none;
        const auto where = whereIs(zone);
        const auto* fill = where ? zoneFills().find(where->first, where->second) : nullptr;
        return fill ? fill->polygons : none;
    }

    bool Board::zoneFilled(const board::ZoneItem& zone) const {
        const auto where = whereIs(zone);
        const auto* fill = where ? zoneFills().find(where->first, where->second) : nullptr;
        return fill && fill->filled;
    }

    Result<void> Board::setZoneFill(const board::ZoneItem& zone, std::vector<board::FilledPolygon> polygons, bool filled) {
        const auto where = whereIs(zone);
        if (!where) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the zone is not on this board"});
        }
        board::ZoneFills fills = zoneFills();
        fills.set(where->first, where->second, {filled, std::move(polygons)});
        _jobs.ensure().setFills(std::move(fills));
        return {};
    }

    board::Content Board::contentWithFills() const {
        board::Content out = content();
        const auto& fills = zoneFills();
        for (auto it = zones(); it != ZoneIterator(); ++it) {
            const auto* fill = fills.find(itemIds()[it.itemIndex()], it.childIndex());
            if (!fill) {
                continue;
            }
            if (const auto child = it.childIndex()) {
                qicad::get<board::FootprintInstanceItem>(out.items[it.itemIndex()]).footprint.zoneFills.push_back({*child, fill->filled, fill->polygons});
            } else {
                out.zoneFills.push_back({it.itemIndex(), fill->filled, fill->polygons});
            }
        }
        return out;
    }

    void Board::setStandardInputs(const Environment& environment, const CustomRules* rules, const std::set<drc::KiCadQuirk>& kicadQuirks) {
        _jobs.ensure().setInputs(environment, rules, kicadQuirks);
    }

    std::uint64_t Board::startJobOf(board::JobKind kind) {
        auto& jobs = _jobs.ensure();
        jobs.engine.want(kind);
        jobs.pump(*this);
        return jobs.engine.id();
    }

    Result<bool> Board::jobFinished(board::JobKind kind, std::uint64_t jobs, bool wait) {
        auto* own = _jobs.get();
        if (!own || own->engine.id() != jobs) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the job is not one of this board's"});
        }
        for (;;) {
            own->engine.want(kind);
            own->pump(*this);
            if (own->engine.isCurrent(kind)) {
                return true;
            }
            if (!wait) {
                return false;
            }
            own->engine.waitForFinished();
        }
    }

#if QICAD_EVENT_LOOP != QICAD_EVENT_LOOP_NONE
    void Board::whenFinished(std::function<std::function<void()>(Board&)> waiting) {
        auto& jobs = _jobs.ensure();
        jobs.waiting.push_back(std::move(waiting));
        const auto ask = [loop = detail::EventLoop::ofThisThread(), where = location()] {
            loop->post([where] {
                detail::callFinished(where, [](Board& document) -> auto& { return document._jobs.get()->waiting; });
            });
        };
        jobs.engine.setWakeHandler(ask);
        // The job may have finished already.
        ask();
    }
#endif

    template <board::JobKind Kind>
    board::JobOutcome<Kind> Board::jobOutcome() const {
        const auto& held = _jobs.get()->engine.slot<Kind>();
        if (held.error) {
            return std::unexpected(*held.error);
        }
        if constexpr (std::is_void_v<board::JobResult_t<Kind>>) {
            return {};
        } else if constexpr (Kind == board::JobKind::Clearances) {
            // Shared with what holds it, and points into.
            return std::shared_ptr<const board::JobResult_t<Kind>>(held.value, &held.value->resolver);
        } else if constexpr (Kind == board::JobKind::ZoneFill) {
            // Shared with what holds it, and points into.
            return std::shared_ptr<const board::JobResult_t<Kind>>(held.value, &held.value->fills);
        } else if constexpr (Kind == board::JobKind::DesignRules) {
            return held.value->report;
        } else {
            return held.value;
        }
    }

    template board::JobOutcome<board::JobKind::Snapshot> Board::jobOutcome<board::JobKind::Snapshot>() const;
    template board::JobOutcome<board::JobKind::TextSubstitution> Board::jobOutcome<board::JobKind::TextSubstitution>() const;
    template board::JobOutcome<board::JobKind::SpatialIndex> Board::jobOutcome<board::JobKind::SpatialIndex>() const;
    template board::JobOutcome<board::JobKind::Clearances> Board::jobOutcome<board::JobKind::Clearances>() const;
    template board::JobOutcome<board::JobKind::ZoneFill> Board::jobOutcome<board::JobKind::ZoneFill>() const;
    template board::JobOutcome<board::JobKind::DesignRules> Board::jobOutcome<board::JobKind::DesignRules>() const;

    void Board::commitJobs() {
        if (auto* jobs = _jobs.get()) {
            jobs->pump(*this);
        }
    }

    bool Board::jobsPending() const noexcept {
        const auto* jobs = _jobs.get();
        return jobs && jobs->engine.pending();
    }

    void Board::waitForJobs() {
        auto* jobs = _jobs.get();
        if (!jobs) {
            return;
        }
        for (;;) {
            jobs->pump(*this);
            if (!jobs->engine.pending()) {
                return;
            }
            jobs->engine.waitForFinished();
        }
    }

    void Board::setJobsReadyHandler(std::function<void()> handler) { _jobs.ensure().engine.setReadyHandler(std::move(handler)); }

    bool Board::jobCurrent(board::JobKind kind) const noexcept {
        const auto* jobs = _jobs.get();
        return jobs && jobs->engine.tagOf(kind) == jobs->tagOf(*this);
    }

    std::optional<Error> Board::jobError(board::JobKind kind) const { return jobCurrent(kind) ? _jobs.get()->engine.errorOf(kind) : std::nullopt; }

    std::shared_ptr<const board::SpatialIndex> Board::spatialIndex() const noexcept {
        if (!jobCurrent(board::JobKind::SpatialIndex)) {
            return nullptr;
        }
        return _jobs.get()->engine.slot<board::JobKind::SpatialIndex>().value;
    }

}  // namespace qicad
