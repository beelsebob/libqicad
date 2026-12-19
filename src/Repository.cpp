/// @file
/// What text may ask of a git repository: see Detail/Repository.hpp.
#include "Detail/Repository.hpp"

#include <git2.h>

#include <map>
#include <queue>
#include <set>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace qicad::detail {

    namespace {

        /// Starts libgit2 once, for the life of the process.
        void initialise() {
            static std::once_flag once;
            std::call_once(once, [] { git_libgit2_init(); });
        }

        /// Frees a libgit2 object with `free` when it goes out of scope.
        template <typename T, void (*free)(T*)>
        struct Owned {
            T* pointer = nullptr;
            Owned() = default;
            Owned(const Owned&) = delete;
            Owned& operator=(const Owned&) = delete;
            ~Owned() {
                if (pointer) {
                    free(pointer);
                }
            }
            T** out() { return &pointer; }
            T* operator->() const { return pointer; }
            T* get() const { return pointer; }
        };

        using CommitObject = Owned<git_commit, git_commit_free>;
        using Tree = Owned<git_tree, git_tree_free>;
        using TreeEntry = Owned<git_tree_entry, git_tree_entry_free>;
        using Object = Owned<git_object, git_object_free>;
        using Reference = Owned<git_reference, git_reference_free>;
        using RevisionWalk = Owned<git_revwalk, git_revwalk_free>;
        using StatusList = Owned<git_status_list, git_status_list_free>;
        using Description = Owned<git_describe_result, git_describe_result_free>;

        std::string hex(const git_oid* id) {
            char buffer[GIT_OID_MAX_HEXSIZE + 1] = {};
            git_oid_tostr(buffer, sizeof buffer, id);
            return buffer;
        }

        Repository::Commit details(const git_commit* commit) {
            const git_signature* author = git_commit_author(commit);
            const git_signature* committer = git_commit_committer(commit);
            return {hex(git_commit_id(commit)),
                    author->name ? author->name : "",
                    author->email ? author->email : "",
                    committer->name ? committer->name : "",
                    committer->email ? committer->email : "",
                    static_cast<std::int64_t>(git_commit_time(commit))};
        }

        /// The id of `path` in `commit`'s tree, if it has one there.
        std::optional<git_oid> entryId(const git_commit* commit, const std::string& path) {
            Tree tree;
            TreeEntry entry;
            if (git_commit_tree(tree.out(), commit) != 0 || git_tree_entry_bypath(entry.out(), tree.get(), path.c_str()) != 0) {
                return std::nullopt;
            }
            return *git_tree_entry_id(entry.get());
        }

    }  // namespace

    /// The repository as libgit2 holds it.
    struct Repository::Handle {
        git_repository* repository = nullptr;
    };

    Repository::Repository(Handle* handle) : _handle(handle) {}

    Repository::~Repository() {
        git_repository_free(_handle->repository);
        delete _handle;
    }

    std::unique_ptr<Repository> Repository::open(const std::filesystem::path& directory) {
        initialise();
        std::error_code error;
        const std::filesystem::path absolute = std::filesystem::absolute(directory, error);
        git_repository* repository = nullptr;
        if (error || git_repository_open_ext(&repository, absolute.string().c_str(), 0, nullptr) != 0) {
            return nullptr;
        }
        return std::unique_ptr<Repository>(new Repository(new Handle{repository}));
    }

    std::optional<std::string> Repository::headId() const {
        git_oid id;
        if (git_reference_name_to_id(&id, _handle->repository, "HEAD") != 0) {
            return std::nullopt;
        }
        return hex(&id);
    }

    std::optional<std::string> Repository::branch() const {
        Reference head;
        if (git_reference_lookup(head.out(), _handle->repository, "HEAD") != 0 || git_reference_type(head.get()) != GIT_REFERENCE_SYMBOLIC) {
            return std::nullopt;
        }
        const std::string target = git_reference_symbolic_target(head.get());
        constexpr std::string_view prefix = "refs/heads/";
        if (!target.starts_with(prefix)) {
            return std::nullopt;
        }
        return target.substr(prefix.size());
    }

    std::optional<Repository::Commit> Repository::head() const {
        git_oid id;
        CommitObject commit;
        if (git_reference_name_to_id(&id, _handle->repository, "HEAD") != 0 || git_commit_lookup(commit.out(), _handle->repository, &id) != 0) {
            return std::nullopt;
        }
        return details(commit.get());
    }

    std::optional<Repository::Commit> Repository::lastChange(const std::filesystem::path& base, const std::string& file) const {
        const char* workdir = git_repository_workdir(_handle->repository);
        if (!workdir || file.empty()) {
            return std::nullopt;
        }
        std::error_code error;
        const std::filesystem::path target = std::filesystem::weakly_canonical(std::filesystem::absolute(base / file, error), error);
        const std::filesystem::path root = std::filesystem::weakly_canonical(std::filesystem::path(workdir), error);
        const std::filesystem::path relative = target.lexically_relative(root);
        if (error || relative.empty() || *relative.begin() == "..") {
            return std::nullopt;
        }
        const std::string path = relative.generic_string();
        // In time order from the head, the oldest of the first run of
        // commits holding one copy of the file (a tree, for a directory).
        // The walk is its own rather than the library's, which reads all
        // of history before giving any of it: an object missing here ends
        // the walk with what was found before it.
        struct Pending {
            std::int64_t time;
            std::size_t order;  ///< Of equal times, the first queued first.
            git_oid id;
            bool operator<(const Pending& other) const { return time != other.time ? time < other.time : order > other.order; }
        };
        std::priority_queue<Pending> pending;
        std::set<std::string> queued;
        const auto queue = [&](const git_oid& id) {
            if (!queued.insert(hex(&id)).second) {
                return true;
            }
            CommitObject commit;
            if (git_commit_lookup(commit.out(), _handle->repository, &id) != 0) {
                return false;
            }
            pending.push({static_cast<std::int64_t>(git_commit_time(commit.get())), queued.size(), id});
            return true;
        };
        git_oid head;
        if (git_reference_name_to_id(&head, _handle->repository, "HEAD") != 0 || !queue(head)) {
            return std::nullopt;
        }
        std::optional<git_oid> current;
        std::optional<Commit> out;
        while (!pending.empty()) {
            const git_oid id = pending.top().id;
            pending.pop();
            CommitObject commit;
            if (git_commit_lookup(commit.out(), _handle->repository, &id) != 0) {
                break;
            }
            const auto here = entryId(commit.get(), path);
            if (here || current) {
                if (!here || (current && git_oid_cmp(&*current, &*here) != 0)) {
                    break;
                }
                current = here;
                out = details(commit.get());
            }
            bool complete = true;
            for (unsigned parent = 0; parent < git_commit_parentcount(commit.get()); ++parent) {
                complete = complete && queue(*git_commit_parent_id(commit.get(), parent));
            }
            if (!complete) {
                break;
            }
        }
        return out;
    }

    std::optional<Repository::Label> Repository::nearestLabel(const std::string& pattern, bool anyTags) const {
        // The matching tags, by the commit each names; of several on one
        // commit, the last the library lists.
        git_strarray names{};
        if (git_tag_list_match(&names, pattern.empty() ? "*" : pattern.c_str(), _handle->repository) != 0) {
            return std::nullopt;
        }
        std::map<std::string, std::string> byCommit;
        for (std::size_t i = 0; i < names.count; ++i) {
            const std::string tag = names.strings[i];
            Object object;
            if (git_revparse_single(object.out(), _handle->repository, ("refs/tags/" + tag).c_str()) != 0 ||
                (git_object_type(object.get()) != GIT_OBJECT_TAG && !anyTags)) {
                continue;
            }
            Object target;
            if (git_object_peel(target.out(), object.get(), GIT_OBJECT_COMMIT) == 0) {
                byCommit.insert_or_assign(hex(git_object_id(target.get())), tag);
            }
        }
        git_strarray_dispose(&names);
        if (byCommit.empty()) {
            return std::nullopt;
        }
        RevisionWalk walk;
        if (git_revwalk_new(walk.out(), _handle->repository) != 0 || git_revwalk_push_head(walk.get()) != 0) {
            return std::nullopt;
        }
        git_revwalk_sorting(walk.get(), GIT_SORT_TOPOLOGICAL | GIT_SORT_TIME);
        // The first tagged commit met, and the commits visited before it.
        std::size_t distance = 0;
        git_oid id;
        while (git_revwalk_next(&id, walk.get()) == 0) {
            if (const auto tag = byCommit.find(hex(&id)); tag != byCommit.end()) {
                return Label{tag->second, distance};
            }
            ++distance;
        }
        return std::nullopt;
    }

    std::optional<bool> Repository::dirty(bool untracked) const {
        if (git_repository_is_bare(_handle->repository)) {
            return std::nullopt;
        }
        git_status_options options;
        git_status_options_init(&options, GIT_STATUS_OPTIONS_VERSION);
        options.show = GIT_STATUS_SHOW_INDEX_AND_WORKDIR;
        options.flags = untracked ? GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_RECURSE_UNTRACKED_DIRS : 0;
        StatusList list;
        if (git_status_list_new(list.out(), _handle->repository, &options) != 0) {
            return std::nullopt;
        }
        return git_status_list_entrycount(list.get()) > 0;
    }

}  // namespace qicad::detail
