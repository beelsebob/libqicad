/// @file
/// The connectivity of a schematic hierarchy, as `docs/Schematic
/// Connectivity.md` derives it: each sheet instance's geometric islands, joined
/// by name and through the hierarchy, named by their strongest driver, with
/// their buses' members and their net classes.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/DesignRules.hpp"
#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicGraph.hpp"
#include "Detail/SchematicJobs.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad::detail {

    namespace {

        /// The distance from `p` to the segment `a`-`b`, in millimetres.
        double distanceTo(const Point2d& p, const Point2d& a, const Point2d& b) {
            const Vector2d d = b - a;
            const double length2 = d.dot(d);
            double t = length2 > 0.0 ? (p - a).dot(d) / length2 : 0.0;
            t = std::clamp(t, 0.0, 1.0);
            const Point2d q = a + d * t;
            return (p - q).magnitude();
        }

        void addBRep(const geo::BRep2d& brep, std::vector<Point2d>& out) {
            for (const auto& loop : brep.loops) {
                for (const auto& edge : loop.edges) {
                    out.push_back(geo::BRep2d::startPoint(edge));
                    out.push_back(geo::BRep2d::endPoint(edge));
                }
            }
        }

    }  // namespace

    double RuleAreaOutline::distance(const Point2d& p) const {
        double best = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < points.size(); ++i) {
            best = std::min(best, distanceTo(p, points[i], points[(i + 1) % points.size()]));
        }
        return best;
    }

    bool RuleAreaOutline::contains(const Point2d& p, double tolerance) const {
        if (points.size() < 3) {
            return false;
        }
        if (distance(p) <= tolerance) {
            return true;
        }
        bool inside = false;
        for (std::size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
            const Point2d& a = points[i];
            const Point2d& b = points[j];
            if ((a.y() > p.y()) != (b.y() > p.y()) && p.x() < (b.x() - a.x()) * (p.y() - a.y()) / (b.y() - a.y()) + a.x()) {
                inside = !inside;
            }
        }
        return inside;
    }

    bool RuleAreaOutline::touches(const geo::Box2d& box) const {
        const Point2d low = box.min();
        const Point2d high = box.max();
        const Point2d a = low;
        const Point2d b(high.x(), low.y());
        const Point2d c = high;
        const Point2d d(low.x(), high.y());
        const bool vertexInside =
            std::ranges::any_of(points, [&](const Point2d& v) { return v.x() >= low.x() && v.x() <= high.x() && v.y() >= low.y() && v.y() <= high.y(); });
        return vertexInside || overlaps(a, b, 0.0) || overlaps(b, c, 0.0) || overlaps(c, d, 0.0) || overlaps(d, a, 0.0);
    }

    bool RuleAreaOutline::overlaps(const Point2d& a, const Point2d& b, double tolerance) const {
        if (contains(a, tolerance) || contains(b, tolerance)) {
            return true;
        }
        const auto side = [](const Point2d& p, const Point2d& q, const Point2d& r) {
            const double v = (q.x() - p.x()) * (r.y() - p.y()) - (q.y() - p.y()) * (r.x() - p.x());
            return (v > 0.0) - (v < 0.0);
        };
        const auto within = [](const Point2d& p, const Point2d& q, const Point2d& r) {
            return std::min(p.x(), q.x()) <= r.x() && r.x() <= std::max(p.x(), q.x()) && std::min(p.y(), q.y()) <= r.y() && r.y() <= std::max(p.y(), q.y());
        };
        for (const Point2d& vertex : points) {
            if (distanceTo(vertex, a, b) <= tolerance) {
                return true;
            }
        }
        for (std::size_t i = 0; i < points.size(); ++i) {
            const Point2d& c = points[i];
            const Point2d& d = points[(i + 1) % points.size()];
            const int abc = side(a, b, c);
            const int abd = side(a, b, d);
            const int cda = side(c, d, a);
            const int cdb = side(c, d, b);
            if (abc * abd < 0 && cda * cdb < 0) {
                return true;
            }
            // Touching: an end of one on the other.
            if ((abc == 0 && within(a, b, c)) || (abd == 0 && within(a, b, d)) || (cda == 0 && within(c, d, a)) || (cdb == 0 && within(c, d, b))) {
                return true;
            }
        }
        return false;
    }

    RuleAreaOutline ruleAreaOutline(const schematic::GraphicShape& shape) {
        RuleAreaOutline out;
        std::visit(
            [&](const auto& s) {
                using S = std::decay_t<decltype(s)>;
                if constexpr (std::is_same_v<S, geo::BRep2d>) {
                    addBRep(s, out.points);
                } else if constexpr (std::is_same_v<S, geo::Box2d>) {
                    out.points = {s.min(), Point2d(s.max().x(), s.min().y()), s.max(), Point2d(s.min().x(), s.max().y())};
                } else if constexpr (requires { s.brep(); }) {
                    addBRep(geo::BRep2d(s.brep()), out.points);
                }
            },
            shape);
        // Consecutive edges share their ends: keep each vertex once.
        std::vector<Point2d> unique;
        for (const Point2d& p : out.points) {
            if (unique.empty() || (unique.back() - p).magnitude() > 1e-9) {
                unique.push_back(p);
            }
        }
        if (unique.size() > 1 && (unique.front() - unique.back()).magnitude() <= 1e-9) {
            unique.pop_back();
        }
        out.points = std::move(unique);
        return out;
    }

    namespace {

        using schematic::TextKind;

        // --- geometry -------------------------------------------------------------

        constexpr double unitsPerMillimetre = schematicUnitsPerMillimetre;

        using Outline = RuleAreaOutline;

        Outline outlineOf(const schematic::GraphicShape& shape) { return ruleAreaOutline(shape); }

        // --- union-find -----------------------------------------------------------

        /// Disjoint sets, joined two at a time.
        class Sets {
        public:
            std::size_t add() {
                _parent.push_back(_parent.size());
                return _parent.size() - 1;
            }

            std::size_t find(std::size_t i) {
                while (_parent[i] != i) {
                    _parent[i] = _parent[_parent[i]];
                    i = _parent[i];
                }
                return i;
            }

            void join(std::size_t a, std::size_t b) {
                a = find(a);
                b = find(b);
                if (a != b) {
                    _parent[std::max(a, b)] = std::min(a, b);
                }
            }

            [[nodiscard]] std::size_t size() const { return _parent.size(); }

        private:
            std::vector<std::size_t> _parent;
        };

        // --- names ----------------------------------------------------------------

        std::string escapedName(std::string_view text) { return escapedNetName(text); }

        /// The numbers of `symbol`'s active pins.
        std::vector<std::string> numbersOf(const ResolvedSymbol& symbol) {
            std::vector<std::string> out;
            for (const auto& pin : symbol.pins) {
                out.push_back(pin.number);
            }
            return out;
        }

        std::string firstContact(const std::string& number, std::int64_t version) { return firstPinContact(number, version); }

        /// The FNV-1a hash of `text` (our stand-in for the native UUID hash).
        std::uint32_t fnv1a(std::string_view text) {
            std::uint32_t h = 2166136261U;
            for (const char c : text) {
                h ^= static_cast<unsigned char>(c);
                h *= 16777619U;
            }
            return h;
        }

        // --- buses ----------------------------------------------------------------

        using Aliases = BusAliases;

        /// The members of a group's list, split at unquoted, unescaped spaces
        /// and commas; braces after `^`, `_` or `~` kept in their member.
        /// None when braces nest otherwise.
        std::optional<std::vector<std::string>> groupMembers(std::string_view list) {
            std::vector<std::string> out;
            std::string current;
            bool quoted = false;
            int markup = 0;
            for (std::size_t i = 0; i < list.size(); ++i) {
                const char c = list[i];
                if (c == '\\' && i + 1 < list.size()) {
                    current += list[++i];
                } else if (c == '"') {
                    quoted = !quoted;
                } else if (!quoted && markup == 0 && (c == ' ' || c == ',')) {
                    if (!current.empty()) {
                        out.push_back(std::move(current));
                        current.clear();
                    }
                } else if (c == '{') {
                    if (current.empty() || (current.back() != '^' && current.back() != '_' && current.back() != '~')) {
                        return std::nullopt;
                    }
                    ++markup;
                    current += c;
                } else if (c == '}') {
                    if (markup == 0) {
                        return std::nullopt;
                    }
                    --markup;
                    current += c;
                } else {
                    current += c;
                }
            }
            if (!current.empty()) {
                out.push_back(std::move(current));
            }
            return out;
        }

        /// The leaves of the bus `text` (a member when `member`), each with
        /// the group names above it and a dot; none when it is no bus.
        /// `expanding` holds the aliases being expanded: meeting one again
        /// sets `cyclic`, which invalidates the whole expansion.
        std::optional<std::vector<std::string>> expandBus(std::string_view text, const Aliases& aliases, bool member, std::set<std::string>& expanding,
                                                          bool& cyclic) {
            // An alias name alone is a scalar name; only as a member (`{ADDR}`)
            // does it expand.  An unknown name stays a literal member.
            if (const auto found = aliases.find(std::string(text)); member && found != aliases.end()) {
                if (!expanding.insert(found->first).second) {
                    cyclic = true;
                    return std::nullopt;
                }
                std::vector<std::string> out;
                for (const auto& inner : found->second) {
                    if (auto leaves = expandBus(inner, aliases, true, expanding, cyclic)) {
                        out.insert(out.end(), leaves->begin(), leaves->end());
                    } else {
                        out.push_back(inner);
                    }
                }
                expanding.erase(found->first);
                return out;
            }
            if (auto members = vectorMembers(text)) {
                return members;
            }
            const std::size_t open = text.find('{');
            if (open != std::string_view::npos && !text.empty() && text.back() == '}' &&
                (open == 0 || (text[open - 1] != '^' && text[open - 1] != '_' && text[open - 1] != '~'))) {
                const std::string name(text.substr(0, open));
                if (name.find(' ') != std::string::npos) {
                    return std::nullopt;
                }
                const auto members = groupMembers(text.substr(open + 1, text.size() - open - 2));
                if (!members) {
                    return std::nullopt;
                }
                const std::string prefix = name.empty() ? std::string() : name + ".";
                std::vector<std::string> out;
                for (const auto& inner : *members) {
                    if (auto leaves = expandBus(inner, aliases, true, expanding, cyclic)) {
                        for (const auto& leaf : *leaves) {
                            out.push_back(prefix + leaf);
                        }
                    } else {
                        out.push_back(prefix + inner);
                    }
                }
                return out;
            }
            return std::nullopt;
        }

        /// The bus aliases: the project's map when it has one, else every
        /// sheet's `bus_alias` records (the last of a name winning, the sheets
        /// as a fresh load reaches them: SchematicPage::walk), names and members trimmed.
        Aliases busAliases(const std::vector<SchematicPage>& pages, const Environment& environment) {
            const auto trimmed = [](const std::string& s) {
                const std::size_t a = s.find_first_not_of(" \t");
                const std::size_t b = s.find_last_not_of(" \t");
                return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
            };
            Aliases out;
            const auto add = [&](const std::string& name, const std::vector<std::string>& members) {
                std::vector<std::string> list;
                for (const auto& m : members) {
                    list.push_back(trimmed(m));
                }
                out[trimmed(name)] = std::move(list);
            };
            const auto* settings = environment.project && environment.project->schematicSettings() ? &*environment.project->schematicSettings() : nullptr;
            if (settings && settings->busAliases) {
                for (const auto& [name, members] : *settings->busAliases) {
                    add(name, std::vector<std::string>(members.begin(), members.end()));
                }
                return out;
            }
            std::set<const Schematic*> seen;
            for (const SchematicPage* page : pagesAsWalked(pages)) {
                if (!seen.insert(page->document).second) {
                    continue;
                }
                for (const auto& item : page->document->items()) {
                    if (const auto* alias = qicad::getIf<schematic::BusAliasItem>(&item)) {
                        add(alias->name, std::vector<std::string>(alias->members.begin(), alias->members.end()));
                    }
                }
            }
            return out;
        }

        // --- what is on a page ----------------------------------------------------

        using Node = GraphNode;
        using Port = GraphPort;
        using Segment = GraphSegment;
        using Claim = NameClaim;
        using Page = GraphPage;

        std::string itemUuid(const schematic::Item& item) { return schematicItemUuid(item); }

        std::string netClassField(const std::vector<schematic::Property>& fields, const Environment& scope) {
            for (const auto& field : fields) {
                if (field.name == "Netclass") {
                    return inFieldScope(scope, fields).shownText(field.text.text);
                }
            }
            return {};
        }

        void addClass(std::vector<std::string>& list, const std::string& name) {
            if (!name.empty() && std::ranges::find(list, name) == list.end()) {
                list.push_back(name);
            }
        }

    }  // namespace

    ConnectionPoint connectionPoint(const Point2d& p) { return {std::llround(p.x() * unitsPerMillimetre), std::llround(p.y() * unitsPerMillimetre)}; }

    bool onSegment(const ConnectionPoint& p, const ConnectionPoint& a, const ConnectionPoint& b) {
        const long double dx = static_cast<long double>(b.x - a.x);
        const long double dy = static_cast<long double>(b.y - a.y);
        const long double px = static_cast<long double>(p.x - a.x);
        const long double py = static_cast<long double>(p.y - a.y);
        const long double length2 = dx * dx + dy * dy;
        const long double t = px * dx + py * dy;
        long double distance2 = 0.0L;
        if (length2 == 0.0L || t <= 0.0L) {
            distance2 = px * px + py * py;
        } else if (t >= length2) {
            const long double qx = static_cast<long double>(p.x - b.x);
            const long double qy = static_cast<long double>(p.y - b.y);
            distance2 = qx * qx + qy * qy;
        } else {
            const long double cross = dx * py - dy * px;
            distance2 = cross * cross / length2;
        }
        return distance2 <= 3.0L;
    }

    bool compatible(Contact a, Contact b) {
        const auto one = [](Contact x, Contact y) {
            switch (x) {
                case Contact::Anchor: return y != Contact::Inert;
                case Contact::Wire: return y == Contact::Anchor || y == Contact::Wire || y == Contact::EntryWire;
                case Contact::Bus: return y == Contact::Anchor || y == Contact::Bus || y == Contact::BusBus;
                case Contact::EntryWire: return y == Contact::Anchor || y == Contact::Wire;
                case Contact::BusBus: return y == Contact::Anchor || y == Contact::Bus || y == Contact::BusBus;
                case Contact::Inert: return false;
            }
            return false;
        };
        return one(a, b) && one(b, a);
    }

    bool ranksBefore(const NameClaim& a, const NameClaim& b) {
        const bool padA = a.full.find("-Pad") != std::string::npos;
        const bool padB = b.full.find("-Pad") != std::string::npos;
        return std::tie(a.priority, a.depth, a.preference, padA, a.full, a.uuid, a.path) <
               std::tie(b.priority, b.depth, b.preference, padB, b.full, b.uuid, b.path);
    }

    std::size_t SchematicGraph::pageOf(std::size_t island) const {
        return static_cast<std::size_t>(std::ranges::upper_bound(offset, island) - offset.begin()) - 1;
    }

    std::string escapedNetName(std::string_view text) {
        std::string out;
        for (const char c : text) {
            if (c == '/') {
                out += "{slash}";
            } else if (c != '\r' && c != '\n') {
                out += c;
            }
        }
        return out;
    }

    std::optional<std::vector<std::string>> pinContacts(const std::string& number, std::int64_t version) {
        if (version < 20250901 || number.empty() || number.front() != '[') {
            return std::vector<std::string>{number};
        }
        if (number.size() < 2 || number.back() != ']') {
            return std::nullopt;
        }
        const bool escaping = version >= 20260622;
        // The items, split at unescaped commas, each with where its unescaped
        // hyphens are.
        struct Piece {
            std::string text;
            std::vector<std::size_t> hyphens;
        };
        std::vector<Piece> pieces(1);
        for (std::size_t i = 1; i + 1 < number.size(); ++i) {
            const char c = number[i];
            if (escaping && c == '\\') {
                if (i + 2 >= number.size()) {
                    return std::nullopt;
                }
                pieces.back().text += number[++i];
            } else if (c == ',') {
                pieces.emplace_back();
            } else if (c == '[' || c == ']') {
                return std::nullopt;
            } else {
                if (c == '-') {
                    pieces.back().hyphens.push_back(pieces.back().text.size());
                }
                pieces.back().text += c;
            }
        }
        const auto split = [](std::string_view part) -> std::optional<std::pair<std::string, std::uint64_t>> {
            std::size_t digits = part.size();
            while (digits > 0 && part[digits - 1] >= '0' && part[digits - 1] <= '9') {
                --digits;
            }
            if (digits == part.size() || part.size() - digits > 18) {
                return std::nullopt;
            }
            return std::pair{std::string(part.substr(0, digits)), std::stoull(std::string(part.substr(digits)))};
        };
        std::vector<std::string> out;
        for (const Piece& piece : pieces) {
            if (piece.text.empty()) {
                return std::nullopt;
            }
            if (piece.hyphens.empty()) {
                out.push_back(piece.text);
                continue;
            }
            if (piece.hyphens.size() > 1) {
                return std::nullopt;
            }
            const std::size_t hyphen = piece.hyphens.front();
            const auto from = split(std::string_view(piece.text).substr(0, hyphen));
            const auto to = split(std::string_view(piece.text).substr(hyphen + 1));
            if (!from || !to || from->first != to->first || from->second > to->second || to->second - from->second > 100000) {
                return std::nullopt;
            }
            for (std::uint64_t n = from->second; n <= to->second; ++n) {
                out.push_back(from->first + std::to_string(n));
            }
        }
        return out;
    }

    std::string firstPinContact(const std::string& number, std::int64_t version) {
        if (version < 20250901 || number.size() < 2 || number.front() != '[' || number.back() != ']') {
            return number;
        }
        const bool escaping = version >= 20260622;
        // The first item, up to an unescaped comma, and where its unescaped hyphen is.
        std::string item;
        std::optional<std::size_t> hyphen;
        for (std::size_t i = 1; i + 1 < number.size(); ++i) {
            const char c = number[i];
            if (escaping && c == '\\' && i + 2 < number.size()) {
                item += number[++i];
            } else if (c == ',') {
                break;
            } else if (c == '[' || c == ']') {
                return number;
            } else {
                if (c == '-') {
                    if (hyphen) {
                        return number;
                    }
                    hyphen = item.size();
                }
                item += c;
            }
        }
        if (item.empty()) {
            return number;
        }
        if (!hyphen) {
            return item;
        }
        // A range: matching prefixes, decimal suffixes, ascending.
        const auto split = [](std::string_view part) -> std::optional<std::pair<std::string, std::uint64_t>> {
            std::size_t digits = part.size();
            while (digits > 0 && part[digits - 1] >= '0' && part[digits - 1] <= '9') {
                --digits;
            }
            if (digits == part.size() || part.size() - digits > 18) {
                return std::nullopt;
            }
            return std::pair{std::string(part.substr(0, digits)), std::stoull(std::string(part.substr(digits)))};
        };
        const auto from = split(std::string_view(item).substr(0, *hyphen));
        const auto to = split(std::string_view(item).substr(*hyphen + 1));
        if (!from || !to || from->first != to->first || from->second > to->second) {
            return number;
        }
        return from->first + std::to_string(from->second);
    }

    /// A vector's members: PREFIX[M..N]SUFFIX, ascending, zero-padded when a
    /// bound has a leading zero.  None when `text` is no vector.
    std::optional<std::vector<std::string>> vectorMembers(std::string_view text) {
        const auto marker = [](char c) { return c == '^' || c == '_' || c == '~'; };
        // Markup around the whole name stays on each member.
        if (text.size() > 3 && marker(text[0]) && text[1] == '{' && text.back() == '}') {
            auto inner = vectorMembers(text.substr(2, text.size() - 3));
            if (!inner) {
                return std::nullopt;
            }
            for (auto& member : *inner) {
                member = std::string(text.substr(0, 2)) + member + "}";
            }
            return inner;
        }
        // Markup around only the range is dropped.
        if (const std::size_t wrapped = text.find("{["); wrapped != std::string_view::npos && wrapped > 0 && marker(text[wrapped - 1])) {
            const std::size_t end = text.find("]}", wrapped);
            if (end == std::string_view::npos) {
                return std::nullopt;
            }
            std::string plain(text.substr(0, wrapped - 1));
            plain += text.substr(wrapped + 1, end - wrapped);
            plain += text.substr(end + 2);
            return vectorMembers(plain);
        }
        const std::size_t open = text.find('[');
        if (open == std::string_view::npos || open == 0) {
            return std::nullopt;
        }
        const std::size_t dots = text.find("..", open);
        const std::size_t close = text.find(']', open);
        if (dots == std::string_view::npos || close == std::string_view::npos || dots > close) {
            return std::nullopt;
        }
        const std::string_view prefix = text.substr(0, open);
        const std::string_view first = text.substr(open + 1, dots - open - 1);
        const std::string_view last = text.substr(dots + 2, close - dots - 2);
        const std::string_view suffix = text.substr(close + 1);
        const auto digits = [](std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); };
        if (!digits(first) || !digits(last) || prefix.find(' ') != std::string_view::npos ||
            !std::ranges::all_of(suffix, [](char c) { return c == '+' || c == '-' || c == 'P' || c == 'N'; })) {
            return std::nullopt;
        }
        const std::uint64_t a = std::stoull(std::string(first));
        const std::uint64_t b = std::stoull(std::string(last));
        if (a == b || std::max(a, b) - std::min(a, b) > 100000) {
            return std::nullopt;
        }
        const bool padded = (first.size() > 1 && first[0] == '0') || (last.size() > 1 && last[0] == '0');
        const std::size_t width = padded ? std::max(first.size(), last.size()) : 0;
        std::vector<std::string> out;
        for (std::uint64_t i = std::min(a, b); i <= std::max(a, b); ++i) {
            std::string number = std::to_string(i);
            if (number.size() < width) {
                number.insert(0, width - number.size(), '0');
            }
            out.push_back(std::string(prefix) + number + std::string(suffix));
        }
        return out;
    }

    /// The leaves of the bus label `text`; none when it is no bus, or
    /// its aliases are cyclic (then it is a scalar name).
    std::optional<std::vector<std::string>> busLeaves(std::string_view text, const BusAliases& aliases) {
        std::set<std::string> expanding;
        bool cyclic = false;
        auto out = expandBus(text, aliases, false, expanding, cyclic);
        if (cyclic) {
            return std::nullopt;
        }
        return out;
    }

    /// An item's own UUID text; empty without one.
    std::string schematicItemUuid(const schematic::Item& item) {
        std::string out;
        std::visit(
            [&](const auto& held) {
                if constexpr (requires { held->uuid(); }) {
                    if (const auto& id = held->uuid()) {
                        out = id->str();
                    }
                } else if constexpr (requires { held->uuid; }) {
                    if (const auto& id = held->uuid) {
                        out = id->str();
                    }
                }
            },
            item);
        return out;
    }

    Result<SchematicGraph> schematicGraph(const std::vector<SchematicPage>& pages, const Environment& environment, const std::atomic<bool>* stop) {
        // The connectivity-derived values are empty in its input names.
        const ConnectivityInputScope inputScope;
        const auto stopped = [&] { return stop && stop->load(std::memory_order_relaxed); };
        const Aliases aliases = busAliases(pages, environment);

        // Each page's net path (sheet names escaped) and depth, and the page
        // each sheet symbol places.  The only top-level sheet is `/`; of several,
        // each is under its name.
        std::vector<std::string> netPath(pages.size());
        std::vector<std::size_t> depth(pages.size());
        std::map<std::pair<std::size_t, const schematic::SheetItem*>, std::size_t> childOf;
        for (std::size_t i = 0; i < pages.size(); ++i) {
            netPath[i] = "/";
            for (const std::size_t at : pageAncestry(pages, i)) {
                if (!pages[at].parent && !pages[at].sheet.name) {
                    continue;
                }
                for (const char c : pages[at].sheet.name.value_or("")) {
                    netPath[i] += c == '/' ? std::string("{slash}") : std::string(1, c);
                }
                netPath[i] += "/";
                ++depth[i];
            }
            if (const auto parent = pages[i].parent) {
                childOf[{*parent, pages[i].placing}] = i;
            }
        }

        std::vector<Page> sheets(pages.size());
        std::vector<Claim> claims;
        std::vector<PinWitness> witnesses;
        /// Name-joining keys of each global island.
        std::vector<std::pair<std::string, std::size_t>> keys;
        std::vector<std::size_t> offset(pages.size() + 1, 0);
        /// Pins joined as jumpers, by global island pairs (made after islands).
        std::vector<std::tuple<std::size_t, std::size_t, std::size_t>> jumpers;

        for (std::size_t index = 0; index < pages.size(); ++index) {
            if (stopped()) {
                return std::unexpected(Error{ErrorCode::DocumentChanged, "the schematic changed"});
            }
            const SchematicPage& sheetPage = pages[index];
            const Schematic& document = *sheetPage.document;
            const Environment scope = inSheetScope(environment, pages, index);
            const SheetStatus status = sheetStatus(pages, index, environment.variant);
            Page& page = sheets[index];
            const auto& items = document.items();

            const auto addNode = [&](NodeKind kind, std::size_t item, std::size_t sub = 0) {
                page.nodes.push_back({kind, item, sub});
                return page.nodes.size() - 1;
            };
            const auto addPort = [&](const Point2d& at, std::size_t node, Contact contact) { page.ports.push_back({connectionPoint(at), at, node, contact}); };

            // Claims of this page's items, made once islands are known: by node.
            struct PendingClaim {
                std::size_t node;
                Claim claim;
                /// Name-joining keys.
                std::vector<std::string> keys;
            };
            std::vector<PendingClaim> pending;
            struct PendingPin {
                std::size_t node;
                PinWitness witness;
            };
            std::vector<PendingPin> pendingPins;
            /// Directive labels, by node: their classes.
            std::vector<std::pair<std::size_t, std::string>> directives;
            /// Labels' Netclass fields, by node.
            std::vector<std::pair<std::size_t, std::string>> labelClasses;
            /// Pins of one symbol to join as jumpers: nodes.
            std::vector<std::pair<std::size_t, std::size_t>> joined;

            // Wires and buses first, so that bus entries can see them.
            for (std::size_t i = 0; i < items.size(); ++i) {
                const auto* wire = qicad::getIf<schematic::WireItem>(&items[i]);
                if (wire == nullptr) {
                    continue;
                }
                const std::size_t node = addNode(wire->bus ? NodeKind::Bus : NodeKind::Wire, i);
                const Point2d* previous = nullptr;
                const Point2d* first = nullptr;
                for (const auto& element : wire->points) {
                    const auto* point = std::get_if<Point2d>(&element);
                    if (point == nullptr) {
                        continue;
                    }
                    first = first ? first : point;
                    if (previous) {
                        const double stored = wire->stroke && wire->stroke->width ? std::max(*wire->stroke->width, 0.0) : 0.0;
                        page.segments.push_back({connectionPoint(*previous), connectionPoint(*point), *previous, *point, node, wire->bus, stored});
                    }
                    previous = point;
                }
                if (first) {
                    addPort(*first, node, wire->bus ? Contact::Bus : Contact::Wire);
                    addPort(*previous, node, wire->bus ? Contact::Bus : Contact::Wire);
                }
            }
            const auto touchesBus = [&](const ConnectionPoint& p) {
                return std::ranges::any_of(page.segments, [&](const Segment& s) { return s.bus && onSegment(p, s.a, s.b); });
            };

            for (std::size_t i = 0; i < items.size(); ++i) {
                const auto& item = items[i];
                if (const auto* junction = qicad::getIf<schematic::JunctionItem>(&item)) {
                    const Point2d at = junction->position().position;
                    const bool onBus = touchesBus(connectionPoint(at));
                    if (onBus) {
                        page.busJunctions.insert(i);
                    }
                    addPort(at, addNode(NodeKind::Junction, i), onBus ? Contact::Bus : Contact::Anchor);
                } else if (const auto* entry = qicad::getIf<schematic::BusEntryItem>(&item)) {
                    const Point2d a = entry->position().position;
                    const Point2d b = a + entry->size.value_or(Point2d());
                    const bool busA = touchesBus(connectionPoint(a));
                    const bool busB = touchesBus(connectionPoint(b));
                    const std::size_t node = addNode(NodeKind::Entry, i);
                    // An end on a bus is its bus side, which joins nothing (so
                    // an entry between two buses does not join them); an end
                    // on none joins wires.
                    addPort(a, node, busA ? Contact::Inert : Contact::EntryWire);
                    addPort(b, node, busB ? Contact::Inert : Contact::EntryWire);
                } else if (const auto* text = qicad::getIf<schematic::TextItem>(&item); text != nullptr && text->kind != TextKind::Text) {
                    const std::size_t node = addNode(NodeKind::Label, i);
                    addPort(text->position().position, node, Contact::Anchor);
                    const Environment fieldScope = inFieldScope(scope, text->properties);
                    const std::string netClass = netClassField(text->properties, scope);
                    if (text->kind == TextKind::DirectiveLabel) {
                        directives.emplace_back(node, netClass);
                        continue;
                    }
                    labelClasses.emplace_back(node, netClass);
                    const std::string name = escapedName(fieldScope.withTextScope(netValues(nullptr, {}, text->shape)).shownText(decodedBraceEscapes(text->text.text)));
                    if (name.empty()) {
                        continue;
                    }
                    Claim claim;
                    claim.name = name;
                    claim.depth = depth[index];
                    claim.uuid = text->uuid() ? text->uuid()->str() : std::string();
                    claim.path = sheetPage.sheet.path;
                    claim.page = index;
                    std::vector<std::string> joinKeys;
                    const std::string local = "L\x1f" + std::to_string(index) + "\x1f" + name;
                    switch (text->kind) {
                        case TextKind::GlobalLabel:
                            claim.priority = 1;
                            claim.global = true;
                            claim.full = name;
                            joinKeys = {"G\x1f" + name, local};
                            break;
                        case TextKind::Label:
                            claim.priority = 5;
                            claim.full = netPath[index] + name;
                            joinKeys = {local};
                            break;
                        case TextKind::HierarchicalLabel:
                            claim.priority = 6;
                            claim.full = netPath[index] + name;
                            joinKeys = {local, "H\x1f" + std::to_string(index) + "\x1f" + name};
                            break;
                        default:
                            break;
                    }
                    pending.push_back({node, std::move(claim), std::move(joinKeys)});
                } else if (const auto* sheet = qicad::getIf<schematic::SheetItem>(&item)) {
                    const auto child = childOf.find({index, sheet});
                    const std::optional<Environment> childScope =
                        child != childOf.end() ? std::optional<Environment>(inSheetScope(environment, pages, child->second)) : std::nullopt;
                    for (std::size_t k = 0; k < sheet->pins.size(); ++k) {
                        const auto& pin = sheet->pins[k];
                        const std::size_t node = addNode(NodeKind::SheetPin, i, k);
                        addPort(pin.position().position, node, Contact::Anchor);
                        const std::string name = escapedName((childScope ? *childScope : scope).withTextScope(netValues(nullptr, {}, pin.shape)).shownText(decodedBraceEscapes(pin.text.text)));
                        if (name.empty()) {
                            continue;
                        }
                        Claim claim;
                        claim.priority = 7;
                        claim.name = name;
                        claim.full = netPath[index] + name;
                        claim.depth = depth[index];
                        claim.preference = pin.shape == schematic::LabelShape::Output ? 0 : 1;
                        claim.uuid = pin.uuid() ? pin.uuid()->str() : std::string();
                        claim.path = sheetPage.sheet.path;
                        claim.page = index;
                        std::vector<std::string> joinKeys;
                        if (child != childOf.end()) {
                            joinKeys.push_back("H\x1f" + std::to_string(child->second) + "\x1f" + name);
                        }
                        pending.push_back({node, std::move(claim), std::move(joinKeys)});
                    }
                } else if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&item)) {
                    auto resolved = resolveSymbol(document, *symbol, sheetPage.sheet.path);
                    if (!resolved) {
                        continue;
                    }
                    page.symbols.emplace(i, *resolved);
                    const Symbol* definition = resolved->definition;
                    const auto power = definition ? definition->power() : std::nullopt;
                    const StringMap values = symbolValues(document, *symbol, sheetPage.sheet.path, scope, status);
                    const auto value = [&](const char* name) {
                        const auto found = values.find(name);
                        return found == values.end() ? std::string() : found->second;
                    };
                    // A pad is of its component, so is named by the package's reference; a pin by name is of its unit.
                    const std::string reference = sheetPage.packageReferenceOf(*symbol, recordedReference(*symbol, sheetPage.sheet.path));
                    const std::string displayed = value("Reference");
                    const std::string uuid = symbol->uuid() ? symbol->uuid()->str() : std::string();
                    const bool names = symbol->onBoard && !status.excludeFromBoard && !reference.starts_with('#');
                    std::string powerName;
                    if (power) {
                        for (const auto& property : symbol->properties) {
                            if (property.name == "Value") {
                                powerName = escapedName(inSymbolScope(scope, document, *symbol, sheetPage.sheet.path, status)
                                                                    .withTextScope(unresolvedPinNets(numbersOf(*resolved)))
                                                                    .shownText(decodedBraceEscapes(property.text.text)));
                                break;
                            }
                        }
                    }
                    // Library base names, and which are shared by pins of other numbers.
                    std::vector<std::string> baseNames;
                    for (const auto& pin : resolved->pins) {
                        std::string base = pin.name;
                        if (pin.alternate && pin.library->name) {
                            const std::string& stored = pin.library->name->text.text;
                            base = stored == "~" && document.version() < 20250318 ? std::string() : stored;
                        }
                        baseNames.push_back(base);
                    }
                    std::map<std::string, std::size_t> firstOfNumber;
                    for (std::size_t k = 0; k < resolved->pins.size(); ++k) {
                        const auto& pin = resolved->pins[k];
                        if (!pin.library->at) {
                            continue;
                        }
                        const Point2d at = geo::transformPoint(resolved->matrix, pin.library->at->position);
                        const std::size_t node = addNode(NodeKind::Pin, i, k);
                        const bool noConnect = pin.type == schematic::PinElectricalType::NoConnect;
                        addPort(at, node, noConnect ? Contact::Inert : Contact::Anchor);
                        // Duplicate numbers join as jumpers when the symbol says so.
                        if (definition && definition->duplicatePinNumbersAreJumpers().value_or(false)) {
                            if (const auto [found, fresh] = firstOfNumber.emplace(pin.number, node); !fresh) {
                                joined.emplace_back(found->second, node);
                            }
                        }
                        const bool powerIn = pin.type == schematic::PinElectricalType::PowerIn;
                        if (powerIn && (power || pin.library->hide.value_or(false))) {
                            Claim claim;
                            claim.depth = depth[index];
                            claim.uuid = uuid;
                            claim.path = sheetPage.sheet.path;
                            claim.page = index;
                            if (power == schematic::PowerKind::Local) {
                                claim.priority = 4;
                                claim.name = powerName;
                                claim.full = netPath[index] + powerName;
                                pending.push_back({node, claim, {"L\x1f" + std::to_string(index) + "\x1f" + powerName}});
                            } else {
                                claim.priority = 2;
                                claim.global = true;
                                claim.name = power ? powerName : escapedName(baseNames[k]);
                                claim.full = claim.name;
                                claim.preference = power ? 0 : 1;
                                if (!claim.name.empty()) {
                                    pending.push_back({node, claim, {"G\x1f" + claim.name, "L\x1f" + std::to_string(index) + "\x1f" + claim.name}});
                                }
                            }
                            if (power) {
                                continue;
                            }
                        }
                        PinWitness witness;
                        witness.page = index;
                        witness.node = node;
                        witness.depth = depth[index];
                        witness.onPowerSymbol = power.has_value();
                        witness.names = names && !power;
                        witness.noConnectType = noConnect;
                        witness.reference = reference;
                        witness.displayed = displayed;
                        witness.name = baseNames[k];
                        witness.number = pin.number;
                        witness.pad = firstContact(pin.number, document.version());
                        for (std::size_t m = 0; m < resolved->pins.size(); ++m) {
                            if (baseNames[m] == baseNames[k] && resolved->pins[m].number != pin.number) {
                                witness.nameDuplicated = true;
                            }
                        }
                        witness.uuid = uuid;
                        witness.path = sheetPage.sheet.path;
                        pendingPins.push_back({node, std::move(witness)});
                    }
                    // Jumper groups: pins whose numbers share a group.
                    if (definition) {
                        for (const auto& group : definition->jumperPinGroups()) {
                            std::optional<std::size_t> first;
                            for (std::size_t n = 0; n < page.nodes.size(); ++n) {
                                const Node& node = page.nodes[n];
                                if (node.kind == NodeKind::Pin && node.item == i &&
                                    std::ranges::find(group, resolved->pins[node.sub].number) != group.end()) {
                                    if (first) {
                                        joined.emplace_back(*first, n);
                                    } else {
                                        first = n;
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Islands: at each port's position, everything there joins what it
            // may (exact ports, and segments passing through).
            Sets islands;
            for (std::size_t n = 0; n < page.nodes.size(); ++n) {
                (void)islands.add();
            }
            std::map<ConnectionPoint, std::vector<std::size_t>> at;
            for (std::size_t p = 0; p < page.ports.size(); ++p) {
                at[page.ports[p].at].push_back(p);
            }
            for (const auto& [point, here] : at) {
                std::vector<std::pair<std::size_t, Contact>> contacts;
                for (const std::size_t p : here) {
                    contacts.emplace_back(page.ports[p].node, page.ports[p].contact);
                }
                for (const auto& s : page.segments) {
                    if (onSegment(point, s.a, s.b)) {
                        contacts.emplace_back(s.node, s.bus ? Contact::Bus : Contact::Wire);
                    }
                }
                for (std::size_t a = 0; a < contacts.size(); ++a) {
                    for (std::size_t b = a + 1; b < contacts.size(); ++b) {
                        if (contacts[a].first != contacts[b].first && compatible(contacts[a].second, contacts[b].second)) {
                            islands.join(contacts[a].first, contacts[b].first);
                        }
                    }
                }
            }
            for (const auto& [a, b] : joined) {
                islands.join(a, b);
            }
            std::map<std::size_t, std::size_t> numbered;
            page.island.resize(page.nodes.size());
            for (std::size_t n = 0; n < page.nodes.size(); ++n) {
                const auto [found, fresh] = numbered.emplace(islands.find(n), numbered.size());
                page.island[n] = found->second;
            }
            page.islands = numbered.size();
            page.bus.assign(page.islands, false);
            page.classes.assign(page.islands, {});
            for (std::size_t n = 0; n < page.nodes.size(); ++n) {
                if (page.nodes[n].kind == NodeKind::Bus || (page.nodes[n].kind == NodeKind::Entry && std::ranges::any_of(page.ports, [&](const Port& p) {
                                                                return p.node == n && p.contact == Contact::BusBus;
                                                            }))) {
                    page.bus[page.island[n]] = true;
                }
            }
            offset[index + 1] = offset[index] + page.islands;

            // Classes: labels' and directive labels' own fields, then rule areas'.
            for (const auto& [node, name] : labelClasses) {
                addClass(page.classes[page.island[node]], name);
            }
            for (const auto& [node, name] : directives) {
                addClass(page.classes[page.island[node]], name);
            }
            constexpr double edgeTolerance = 5.0 / unitsPerMillimetre;
            for (const auto& item : items) {
                const auto* area = qicad::getIf<schematic::RuleAreaItem>(&item);
                if (area == nullptr) {
                    continue;
                }
                const Outline outline = outlineOf(area->boundary.shape);
                if (outline.points.size() < 3) {
                    continue;
                }
                std::vector<std::string> areaClasses;
                for (const auto& [node, name] : directives) {
                    const auto& label = qicad::get<schematic::TextItem>(items[page.nodes[node].item]);
                    if (outline.distance(label.position().position) <= edgeTolerance) {
                        page.attachedDirectives.insert(node);
                        addClass(areaClasses, name);
                    }
                }
                if (areaClasses.empty()) {
                    continue;
                }
                std::set<std::size_t> touched;
                for (const auto& s : page.segments) {
                    // The stroked segment, by its stored width (not its class's).
                    if (outline.overlaps(s.from, s.to, std::max(edgeTolerance, s.width / 2.0))) {
                        touched.insert(page.island[s.node]);
                    }
                }
                for (const auto& p : page.ports) {
                    if (p.contact != Contact::Inert && outline.contains(p.where, edgeTolerance)) {
                        touched.insert(page.island[p.node]);
                    }
                }
                for (const std::size_t island : touched) {
                    for (const auto& name : areaClasses) {
                        addClass(page.classes[island], name);
                    }
                }
            }

            // An island's kind is its strongest claim's: a bus expression
            // makes it a bundle, any other name a scalar; else its geometry.
            {
                std::map<std::size_t, const Claim*> strongest;
                for (const auto& entry : pending) {
                    auto& best = strongest[page.island[entry.node]];
                    if (!best || ranksBefore(entry.claim, *best)) {
                        best = &entry.claim;
                    }
                }
                for (const auto& [island, claim] : strongest) {
                    page.bus[island] = busLeaves(claim->name, aliases).has_value();
                }
            }
            page.lowestUuid.assign(page.islands, std::string());
            for (std::size_t n = 0; n < page.nodes.size(); ++n) {
                const std::string id = itemUuid(items[page.nodes[n].item]);
                auto& lowest = page.lowestUuid[page.island[n]];
                if (!id.empty() && (lowest.empty() || id < lowest)) {
                    lowest = id;
                }
            }

            for (auto& [node, claim, joinKeys] : pending) {
                claim.island = offset[index] + page.island[node];
                claim.node = node;
                const bool bus = page.bus[page.island[node]];
                for (auto& key : joinKeys) {
                    keys.emplace_back(key + (bus ? "\x1f" "B" : "\x1f" "S"), claim.island);
                }
                claims.push_back(std::move(claim));
            }
            for (auto& [node, witness] : pendingPins) {
                witness.island = offset[index] + page.island[node];
                witnesses.push_back(std::move(witness));
            }
        }

        // Join islands by name, through the hierarchy and across it.
        const std::size_t total = offset[pages.size()];
        Sets nets;
        for (std::size_t i = 0; i < total; ++i) {
            (void)nets.add();
        }
        const auto joinKeys = [&](const std::vector<std::pair<std::string, std::size_t>>& list) {
            std::map<std::string, std::size_t> first;
            for (const auto& [key, island] : list) {
                const auto [found, fresh] = first.emplace(key, island);
                if (!fresh) {
                    nets.join(found->second, island);
                }
            }
        };
        joinKeys(keys);
        const auto pageOf = [&](std::size_t island) {
            return static_cast<std::size_t>(std::ranges::upper_bound(offset, island) - offset.begin()) - 1;
        };
        const auto isBus = [&](std::size_t island) {
            const std::size_t page = pageOf(island);
            return sheets[page].bus[island - offset[page]];
        };

        // The winning claim of each component so far.
        const auto winners = [&] {
            std::map<std::size_t, const Claim*> out;
            for (const auto& claim : claims) {
                const std::size_t root = nets.find(claim.island);
                auto& best = out[root];
                if (!best || ranksBefore(claim, *best)) {
                    best = &claim;
                }
            }
            return out;
        };

        // Bus members: a bus's winning name, expanded, names the scalar nets
        // whose own names on the bus's pages match its leaves.
        struct Bundle {
            std::vector<std::string> leaves;
            std::vector<std::string> full;
        };
        std::map<std::size_t, Bundle> bundles;
        std::vector<std::pair<std::string, std::size_t>> memberKeys;
        std::vector<Claim> synthetic;
        {
            const auto best = winners();
            for (const auto& [root, claim] : best) {
                if (!isBus(claim->island)) {
                    continue;
                }
                auto leaves = busLeaves(claim->name, aliases);
                if (!leaves) {
                    continue;
                }
                Bundle bundle;
                bundle.leaves = *leaves;
                for (const auto& leaf : *leaves) {
                    bundle.full.push_back(claim->global ? leaf : netPath[claim->page] + leaf);
                }
                // Each member name that identifies a slot, on the sheet
                // instance of each bus label of the bundle (a global bus's
                // too: its members are not global scalars): the canonical
                // bus's leaves, and those of the other buses joined to it,
                // aligned with them (groups by their leaves past the outer
                // group's name, else by position); an unmatched one keeps a
                // slot of its own.
                struct MemberName {
                    std::string leaf;
                    std::string slot;
                    std::size_t page = 0;
                };
                std::vector<MemberName> names;
                const auto isGroup = [](const std::string& text) { return text.find('{') != std::string::npos && !vectorMembers(text); };
                const auto relative = [](const std::string& text, const std::string& leaf) {
                    const std::string outer = text.substr(0, text.find('{'));
                    return !outer.empty() && leaf.starts_with(outer + ".") ? leaf.substr(outer.size() + 1) : leaf;
                };
                std::map<std::string, std::vector<std::string>> slotsOf{{claim->full, bundle.full}};
                for (const auto& other : claims) {
                    if (nets.find(other.island) != root) {
                        continue;
                    }
                    const auto otherLeaves = busLeaves(other.name, aliases);
                    if (!otherLeaves) {
                        continue;
                    }
                    auto known = slotsOf.find(other.full);
                    if (known == slotsOf.end()) {
                        const bool groups = isGroup(claim->name) && isGroup(other.name);
                        std::vector<std::string> slots;
                        for (std::size_t j = 0; j < otherLeaves->size(); ++j) {
                            const std::string& leaf = (*otherLeaves)[j];
                            std::optional<std::size_t> match;
                            if (groups) {
                                for (std::size_t k = 0; k < bundle.leaves.size(); ++k) {
                                    if (relative(claim->name, bundle.leaves[k]) == relative(other.name, leaf)) {
                                        match = k;
                                        break;
                                    }
                                }
                            } else if (j < bundle.leaves.size()) {
                                match = j;
                            }
                            std::string slot = match ? bundle.full[*match] : (other.global ? leaf : netPath[other.page] + leaf);
                            if (!match) {
                                bundle.full.push_back(slot);
                            }
                            slots.push_back(std::move(slot));
                        }
                        known = slotsOf.emplace(other.full, std::move(slots)).first;
                    }
                    for (std::size_t j = 0; j < otherLeaves->size() && j < known->second.size(); ++j) {
                        names.push_back({(*otherLeaves)[j], known->second[j], other.page});
                    }
                }
                for (const auto& scalar : claims) {
                    if (isBus(scalar.island) || scalar.priority <= 3) {
                        continue;
                    }
                    const auto found = std::ranges::find_if(names, [&](const MemberName& m) { return m.leaf == scalar.name && m.page == scalar.page; });
                    if (found == names.end()) {
                        continue;
                    }
                    Claim member = scalar;
                    member.priority = 3;
                    member.full = found->slot;
                    member.global = claim->global;
                    member.depth = claim->depth;
                    member.synthetic = true;
                    memberKeys.emplace_back("M\x1f" + member.full, scalar.island);
                    synthetic.push_back(std::move(member));
                }
                bundles[root] = std::move(bundle);
            }
        }
        joinKeys(memberKeys);
        claims.insert(claims.end(), synthetic.begin(), synthetic.end());

        // Final components, and their names.
        std::map<std::size_t, std::size_t> netIndex;
        schematic::Connectivity out;
        for (std::size_t island = 0; island < total; ++island) {
            const auto [found, fresh] = netIndex.emplace(nets.find(island), out.nets.size());
            if (fresh) {
                out.nets.emplace_back();
            }
            if (isBus(island)) {
                out.nets[found->second].bus = true;
            }
            const std::size_t page = pageOf(island);
            for (const auto& name : sheets[page].classes[island - offset[page]]) {
                addClass(out.nets[found->second].assignedClasses, name);
            }
        }
        const auto netWinners = winners();
        for (const auto& [root, claim] : netWinners) {
            out.nets[netIndex.at(root)].name = claim->full;
        }

        // Automatic names for the rest, from their ordinary pins.
        std::map<std::size_t, std::vector<const PinWitness*>> pinsOf;
        for (const auto& witness : witnesses) {
            pinsOf[nets.find(witness.island)].push_back(&witness);
        }
        std::map<std::string, std::vector<std::size_t>> automatic;
        std::map<std::size_t, std::string> unsuffixed;
        for (const auto& [root, pins] : pinsOf) {
            const std::size_t net = netIndex.at(root);
            if (!out.nets[net].name.empty()) {
                continue;
            }
            std::size_t count = 0;
            for (const auto* pin : pins) {
                count += pin->onPowerSymbol ? 0 : 1;
            }
            std::optional<Claim> chosen;
            for (const auto* pin : pins) {
                if (!pin->names) {
                    continue;
                }
                const bool unconnected = count < 2 || pin->noConnectType;
                const std::string n = escapedName(pin->name);
                const std::string p = escapedName(pin->pad);
                std::string body;
                if (pin->reference.empty() || pin->reference.ends_with('?')) {
                    // The base reference (or the UUID) alone, made unique:
                    // no unit suffix and no pin name.
                    std::string reference = pin->reference.empty() ? pin->uuid : pin->reference;
                    if (!pin->reference.empty()) {
                        char hex[9];
                        std::snprintf(hex, sizeof hex, "%08x", static_cast<unsigned>(fnv1a(pin->uuid)));
                        reference += std::string("-") + hex;
                    }
                    body = reference + "-Pad" + p;
                } else if (!pin->name.empty() && pin->name != pin->number) {
                    body = pin->displayed + "-" + n + (pin->nameDuplicated || unconnected ? "-Pad" + p : std::string());
                } else {
                    body = pin->reference + "-Pad" + p;
                }
                Claim claim;
                claim.full = (unconnected ? "unconnected-(" : "Net-(") + body + ")";
                claim.depth = pin->depth;
                claim.uuid = pin->uuid;
                claim.path = pin->path;
                if (!chosen || ranksBefore(claim, *chosen)) {
                    chosen = claim;
                }
            }
            if (chosen) {
                out.nets[net].name = chosen->full;
                unsuffixed[net] = chosen->full;
                automatic[chosen->full].push_back(net);
            }
        }
        // Colliding weak names: the first, by its sheet UUID path then its
        // lowest item UUID, keeps the name; the rest take the lowest free
        // suffix `_1`, `_2`, ..., skipping names already taken.
        std::map<std::size_t, std::pair<std::string, std::string>> identity;
        for (std::size_t island = 0; island < total; ++island) {
            const std::size_t page = pageOf(island);
            const std::pair<std::string, std::string> key{pages[page].sheet.path, sheets[page].lowestUuid[island - offset[page]]};
            const std::size_t net = netIndex.at(nets.find(island));
            const auto [found, fresh] = identity.emplace(net, key);
            if (!fresh && key < found->second) {
                found->second = key;
            }
        }
        std::set<std::string> taken;
        for (const auto& net : out.nets) {
            if (!net.name.empty()) {
                taken.insert(net.name);
            }
        }
        for (auto& [name, list] : automatic) {
            if (list.size() < 2) {
                continue;
            }
            std::ranges::sort(list, {}, [&](std::size_t net) { return identity.at(net); });
            std::size_t suffix = 1;
            for (std::size_t k = 1; k < list.size(); ++k) {
                while (taken.contains(name + "_" + std::to_string(suffix))) {
                    ++suffix;
                }
                out.nets[list[k]].name = name + "_" + std::to_string(suffix);
                taken.insert(out.nets[list[k]].name);
            }
        }

        // Buses' members, and their classes passed on to them.
        for (const auto& [root, bundle] : bundles) {
            auto& bus = out.nets[netIndex.at(root)];
            bus.members = bundle.full;
        }
        for (const auto& bus : std::vector<schematic::ConnectedNet>(out.nets)) {
            if (!bus.bus || bus.assignedClasses.empty()) {
                continue;
            }
            for (auto& net : out.nets) {
                if (!net.bus && !net.name.empty() && std::ranges::find(bus.members, net.name) != bus.members.end()) {
                    for (const auto& name : bus.assignedClasses) {
                        addClass(net.assignedClasses, name);
                    }
                }
            }
        }

        // Effective classes.
        const project::NetSettings* settings = environment.project && environment.project->netSettings() ? &*environment.project->netSettings() : nullptr;
        for (auto& net : out.nets) {
            if (net.name.empty() || !settings) {
                net.netClass = "Default";
                net.settings = {};
                if (settings) {
                    if (const auto found = std::ranges::find(settings->classes, std::string("Default"), &project::NetClass::name); found != settings->classes.end()) {
                        net.settings = *found;
                    }
                }
                net.settings.name = "Default";
                continue;
            }
            EffectiveNetClass effective = effectiveNetClass(*settings, NetName{net.name}, net.assignedClasses);
            net.netClass = effective.name;
            net.settings = std::move(effective.settings);
        }

        // Local names: each island's strongest claim; islands joined by a
        // shared name on their sheet (not by the hierarchy alone) take the
        // strongest one's, but for each other island's own driver; an island
        // named by nothing but pins takes its net's unsuffixed automatic name.
        Sets sheetGroups;
        for (std::size_t i = 0; i < total; ++i) {
            (void)sheetGroups.add();
        }
        {
            std::map<std::string, std::size_t> first;
            for (const auto& [key, island] : keys) {
                if (!key.starts_with("L\x1f")) {
                    continue;
                }
                const auto [found, fresh] = first.emplace(key, island);
                if (!fresh) {
                    sheetGroups.join(found->second, island);
                }
            }
        }
        std::vector<const Claim*> islandBest(total, nullptr);
        for (const auto& claim : claims) {
            auto& best = islandBest[claim.island];
            if (!best || ranksBefore(claim, *best)) {
                best = &claim;
            }
        }
        std::map<std::pair<std::size_t, std::size_t>, const Claim*> sheetBest;
        for (std::size_t island = 0; island < total; ++island) {
            if (const Claim* claim = islandBest[island]) {
                auto& best = sheetBest[{pageOf(island), sheetGroups.find(island)}];
                if (!best || ranksBefore(*claim, *best)) {
                    best = claim;
                }
            }
        }

        // What each page's items are on.
        for (std::size_t index = 0; index < pages.size(); ++index) {
            const Page& page = sheets[index];
            schematic::SheetConnections connections;
            connections.path = pages[index].sheet.path;
            connections.busJunctions = page.busJunctions;
            for (std::size_t n = 0; n < page.nodes.size(); ++n) {
                const Node& node = page.nodes[n];
                const std::size_t island = offset[index] + page.island[n];
                const std::size_t net = netIndex.at(nets.find(island));
                std::string local;
                const auto strongest = sheetBest.find({index, sheetGroups.find(island)});
                if (const Claim* own = islandBest[island]; own && own->node == n && own->page == index) {
                    local = own->name;
                } else if (strongest != sheetBest.end()) {
                    local = strongest->second->name;
                } else if (const auto found = unsuffixed.find(net); found != unsuffixed.end()) {
                    local = found->second;
                }
                switch (node.kind) {
                    case NodeKind::Pin:
                        connections.symbolPins[{node.item, node.sub}] = net;
                        connections.symbolPinLocalNames[{node.item, node.sub}] = std::move(local);
                        break;
                    case NodeKind::SheetPin:
                        connections.sheetPins[{node.item, node.sub}] = net;
                        connections.sheetPinLocalNames[{node.item, node.sub}] = std::move(local);
                        break;
                    default:
                        connections.items[node.item] = net;
                        connections.itemLocalNames[node.item] = std::move(local);
                        break;
                }
            }
            out.sheets.push_back(std::move(connections));
        }

        SchematicGraph graph;
        graph.offset = std::move(offset);
        graph.netOfIsland.resize(total);
        graph.islandDriver.resize(total);
        for (std::size_t island = 0; island < total; ++island) {
            graph.netOfIsland[island] = netIndex.at(nets.find(island));
            if (const Claim* best = islandBest[island]) {
                graph.islandDriver[island] = static_cast<std::size_t>(best - claims.data());
            }
        }
        graph.netDriver.resize(out.nets.size());
        for (const auto& [root, claim] : netWinners) {
            graph.netDriver[netIndex.at(root)] = static_cast<std::size_t>(claim - claims.data());
        }
        graph.pages = std::move(sheets);
        graph.claims = std::move(claims);
        graph.witnesses = std::move(witnesses);
        graph.netPath = std::move(netPath);
        graph.aliases = aliases;
        graph.connectivity = std::move(out);
        return graph;
    }

    Result<schematic::Connectivity> schematicConnectivity(const std::vector<SchematicPage>& pages, const Environment& environment, const std::atomic<bool>* stop) {
        auto graph = schematicGraph(pages, environment, stop);
        if (!graph) {
            return std::unexpected(graph.error());
        }
        return std::move(graph->connectivity);
    }

}  // namespace qicad::detail
