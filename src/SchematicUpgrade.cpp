/// @file
/// Moving the references and page numbers an older root schematic holds for the
/// files below it to those files, as `docs/KiCad File-Format Conventions.md`
/// describes under "Upgrading schematic instances".
#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/ProjectSheets.hpp"
#include "Detail/Schematic.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/SheetItem.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Schematic/Versions.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

    namespace {

        namespace versions = schematic::versions;
        using detail::ProjectSheets;

        bool ofOtherFile(const schematic::SheetInstance& record) {
            return record.path != "/";
        }

        /// Whether `symbol` has a Value or Footprint for an instance that its own
        /// field could not take.
        bool hasInstanceFields(const schematic::SymbolInstanceItem& symbol) {
            const auto isField = [](const ExtraItem& item) {
                const auto* kept = qicad::getIf<Unrecognized>(&item);
                return kept && (kept->name() == "value" || kept->name() == "footprint");
            };
            return std::ranges::any_of(symbol.instances, [&](const auto& project) {
                return std::ranges::any_of(project.paths, [&](const auto& instance) { return std::ranges::any_of(instance.extra, isField); });
            });
        }

        Error refusal(std::string what) {
            return Error{ErrorCode::ConversionRefused, std::move(what)};
        }

        /// The move itself: nothing is changed until it has all been worked out.
        class InstanceUpgrade {
        public:
            explicit InstanceUpgrade(ProjectSheets project) : _project(std::move(project)) {}

            Result<std::vector<schematic::ChangedSheet>> run() {
                // The root's records start with its file's UUID, whatever the
                // project has for it.
                const auto leading = detail::leadingUuid(*_project.schematic, _project.environment);
                const std::string root = leading ? "/" + leading->str() : std::string("/");
                for (std::size_t index = 0; index < _project.pages.size(); ++index) {
                    const auto& page = _project.pages[index];
                    _pagesOf[page.document].push_back(index);
                    if (page.sheet.path == root || page.sheet.path.starts_with(root + "/")) {
                        _pageAt.emplace(withoutRoot(page.sheet.path), index);
                    }
                }
                moveSheets();
                moveSymbols();
                settleFields();
                if (!_unresolved.empty()) {
                    return std::unexpected(refusal(unresolved()));
                }
                return _project.commit("Upgrade instances");
            }

        private:
            /// A symbol or sheet in a file.
            using Placed = std::pair<std::size_t, std::size_t>;

            /// `path` without the UUID it starts with.
            static std::string withoutRoot(std::string_view path) {
                const std::size_t next = path.find('/', 1);
                return next == std::string_view::npos ? std::string() : std::string(path.substr(next));
            }

            /// The page `path` names something on, and the UUID it ends in; the
            /// page is none if the project has no such page.
            struct Destination {
                std::optional<std::size_t> page;
                std::string uuid;
            };

            Destination destination(const std::string& path) const {
                const std::string below = withoutRoot(path);
                const std::size_t last = below.rfind('/');
                if (last == std::string::npos) {
                    return {};
                }
                const auto found = _pageAt.find(below.substr(0, last));
                return {found == _pageAt.end() ? std::nullopt : std::optional(found->second), below.substr(last + 1)};
            }

            /// The item of type `T` with `uuid` on the page at `index`.
            template <class T>
            std::optional<Placed> placed(std::size_t index, const std::string& uuid) const {
                const Schematic* document = _project.pages[index].document;
                const auto& items = document->items();
                const auto found = std::ranges::find_if(items, [&uuid](const schematic::Item& item) {
                    const auto* held = qicad::getIf<T>(&item);
                    return held && held->uuid() && held->uuid()->str() == uuid;
                });
                if (found == items.end()) {
                    return std::nullopt;
                }
                return Placed{_project.fileOf.at(document), static_cast<std::size_t>(found - items.begin())};
            }

            template <class T>
            T& editable(const Placed& at) {
                return qicad::get<T>(_project.editable(_project.files[at.first], at.second));
            }

            /// The record `item` has of its use on the sheet at `path`, for this
            /// project, made if there is none.
            template <class Path>
            Path& recordOf(std::vector<schematic::InstanceProject<Path>>& projects, const std::string& path) const {
                auto project = std::ranges::find(projects, _project.projectName, &schematic::InstanceProject<Path>::name);
                if (project == projects.end()) {
                    project = projects.insert(projects.end(), schematic::InstanceProject<Path>{_project.projectName, {}, {}});
                }
                auto record = std::ranges::find(project->paths, path, &Path::path);
                if (record == project->paths.end()) {
                    Path fresh;
                    fresh.path = path;
                    record = project->paths.insert(project->paths.end(), std::move(fresh));
                }
                return *record;
            }

            void moveSheets() {
                if (_project.schematic->version() >= versions::perSheetInstances) {
                    return;
                }
                std::vector<schematic::SheetInstance> own;
                for (const auto& record : _project.schematic->sheetInstances()) {
                    if (!ofOtherFile(record)) {
                        own.push_back(record);
                        continue;
                    }
                    const Destination to = destination(record.path);
                    const auto sheet = to.page ? placed<schematic::SheetItem>(*to.page, to.uuid) : std::nullopt;
                    if (!sheet) {
                        _unresolved.push_back("the page number of the sheet " + record.path);
                        continue;
                    }
                    auto& into = recordOf(editable<schematic::SheetItem>(*sheet).instances, _project.pages[*to.page].sheet.path);
                    if (record.page) {
                        into.page = record.page;
                    }
                    into.extra.insert(into.extra.end(), record.extra.begin(), record.extra.end());
                }
                if (own.size() != _project.schematic->sheetInstances().size()) {
                    ownFile().sheetInstances = std::move(own);
                }
            }

            void moveSymbols() {
                const auto& records = _project.schematic->_legacy().symbolInstances();
                if (_project.schematic->version() >= versions::perSymbolInstances || records.empty()) {
                    return;
                }
                for (const auto& record : records) {
                    const Destination to = destination(record.path);
                    const auto symbol = to.page ? placed<schematic::SymbolInstanceItem>(*to.page, to.uuid) : std::nullopt;
                    if (!symbol) {
                        _unresolved.push_back("the reference " + record.reference.value_or("?") + " of the symbol " + record.path);
                        continue;
                    }
                    auto& into = recordOf(editable<schematic::SymbolInstanceItem>(*symbol).instances, _project.pages[*to.page].sheet.path);
                    if (record.reference) {
                        into.reference = record.reference;
                    }
                    if (record.unit) {
                        into.unit = record.unit;
                    }
                    into.extra.insert(into.extra.end(), record.extra.begin(), record.extra.end());
                    auto& texts = _texts[*symbol];
                    texts["Value"][*to.page] = record.value.value_or("");
                    texts["Footprint"][*to.page] = record.footprint.value_or("");
                }
                ownFile().legacy.emplace();
            }

            /// Gives each symbol the Value and Footprint its instances have: it has
            /// one field for them all, so they cannot need different ones.
            void settleFields() {
                for (const auto& [at, fields] : _texts) {
                    const auto& file = _project.files[at.first];
                    const auto& symbol = qicad::get<schematic::SymbolInstanceItem>(_project.itemOf(file, at.second));
                    for (const auto& [name, given] : fields) {
                        const auto field = std::ranges::find(symbol.properties, name, &schematic::Property::name);
                        const std::string local = field == symbol.properties.end() ? std::string() : field->text.text;
                        std::set<std::string> needed;
                        for (const std::size_t page : _pagesOf.at(file.document)) {
                            const auto own = given.find(page);
                            needed.insert(own == given.end() || own->second.empty() ? local : own->second);
                        }
                        if (needed.size() == 1 && *needed.begin() == local) {
                            continue;
                        }
                        const bool shared = std::ranges::any_of(symbol.instances, [this](const auto& project) { return project.name != _project.projectName; });
                        if (needed.size() > 1 || shared) {
                            std::string texts;
                            for (const auto& text : needed) {
                                texts += (texts.empty() ? "\"" : ", \"") + text + "\"";
                            }
                            _unresolved.push_back("the " + name + " of the symbol " + symbol.uuid()->str() + ", which " +
                                                  (needed.size() > 1 ? "differs from one use of its sheet to another (" + texts + ")"
                                                                     : "is " + texts + " here and \"" + local + "\" for other projects"));
                            continue;
                        }
                        setText(editable<schematic::SymbolInstanceItem>(at), name, *needed.begin());
                    }
                }
            }

            static void setText(schematic::SymbolInstanceItem& symbol, const std::string& name, const std::string& text) {
                const auto field = std::ranges::find(symbol.properties, name, &schematic::Property::name);
                if (field != symbol.properties.end()) {
                    field->text.text = text;
                    return;
                }
                schematic::Property added;
                added.name = name;
                added.text.text = text;
                added.position = geo::RigidTransform{symbol.position().position, Angled::degrees(0.0)};
                added.hide = true;
                symbol.properties.push_back(std::move(added));
            }

            ProjectSheets::File& ownFile() { return _project.files[_project.fileOf.at(_project.schematic)]; }

            std::string unresolved() const {
                constexpr std::size_t shown = 10;
                std::string out = "what this older root schematic records for its whole project cannot all be moved to the symbols and sheets it is for: ";
                for (std::size_t i = 0; i < std::min(shown, _unresolved.size()); ++i) {
                    out += (i == 0 ? "" : "; ") + _unresolved[i];
                }
                if (_unresolved.size() > shown) {
                    out += "; and " + std::to_string(_unresolved.size() - shown) + " more";
                }
                return out;
            }

            ProjectSheets _project;
            std::map<std::string, std::size_t> _pageAt;
            std::map<const Schematic*, std::vector<std::size_t>> _pagesOf;
            /// What the records give each symbol's fields, by name and then page.
            std::map<Placed, std::map<std::string, std::map<std::size_t, std::string>>> _texts;
            std::vector<std::string> _unresolved;
        };

    }  // namespace

    namespace detail::sch {

        std::optional<Error> unmovedInstances(const Schematic& schematic) {
            const std::string remedy =
                ", as was done before format " + std::to_string(versions::perSheetInstances) + ": Schematic::upgradeInstances() (`qicad upgrade`) moves them there";
            if (const std::size_t count = schematic._legacy().symbolInstances().size(); count > 0 && schematic.version() < versions::perSymbolInstances) {
                return refusal("this root schematic holds the references of " + std::to_string(count) + " symbol(s) in other files" + remedy);
            }
            if (const auto count = std::ranges::count_if(schematic.sheetInstances(), ofOtherFile);
                count > 0 && schematic.version() < versions::perSheetInstances) {
                return refusal("this root schematic holds the page numbers of " + std::to_string(count) + " sheet(s) in other files" + remedy);
            }
            if (schematic.version() < versions::instanceValueFootprint) {
                for (const auto& item : schematic.items()) {
                    if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item); symbol && hasInstanceFields(*symbol)) {
                        return refusal("the symbol " + (symbol->uuid() ? symbol->uuid()->str() : symbol->libraryId) +
                                       " has different values or footprints for different uses of its sheet, which format " +
                                       std::to_string(versions::instanceValueFootprint) + " and later cannot hold");
                    }
                }
            }
            return std::nullopt;
        }

    }  // namespace detail::sch

    Result<std::vector<schematic::ChangedSheet>> Schematic::upgradeInstances(const Environment& environment) {
        const bool symbols = version() < versions::perSymbolInstances && !_legacy().symbolInstances().empty();
        const bool sheets = version() < versions::perSheetInstances && std::ranges::any_of(sheetInstances(), ofOtherFile);
        if (!symbols && !sheets) {
            return std::vector<schematic::ChangedSheet>{};
        }
        if (!environment.projectPath) {
            return std::unexpected(
                refusal("this older root schematic holds references or page numbers for its whole project, and its project is not known, so there is no "
                        "telling which they belong to"));
        }
        auto project = ProjectSheets::read(*this, environment);
        return project ? InstanceUpgrade(std::move(*project)).run() : std::unexpected(project.error());
    }

}  // namespace qicad
