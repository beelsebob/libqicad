/// @file
/// The expression language shared by modifyItems() and the like, read and
/// evaluated in a language of its own: attributes, own functions, required
/// fields and exclusive attributes, as a Language gives them.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Modification.hpp"
#include "TestFramework.hpp"

namespace {

    using namespace qicad::modification;

    /// An item with fields and two attributes, `@size` and `@kind`.
    class Widget : public Subject {
    public:
        std::map<std::string, std::string, std::less<>> fields;
        double size = 0.0;
        std::string kind;

        [[nodiscard]] std::string field(std::string_view name, bool) const override {
            const auto found = fields.find(name);
            return found == fields.end() ? std::string() : found->second;
        }

        [[nodiscard]] qicad::Result<Value> attribute(std::string_view name) const override {
            if (name == "size") {
                return Number::of(size);
            }
            return kind;
        }
    };

    const Language& widgets() {
        static const Language language = [] {
            Language out;
            out.subject = "widget";
            out.attributes = {{"size", {ValueType::Number, true, true}}, {"kind", {ValueType::Text, true, false}}, {"id", {ValueType::Text, false, false}}};
            out.functions.push_back(LanguageFunction{"twice", {ValueType::Number}, 1, 1, ValueType::Number,
                                                     [](const Subject&, const std::vector<Value>& values, bool) -> qicad::Result<Value> {
                                                         const Number n = std::get<Number>(values[0]);
                                                         return Number{n.value * 2, n.place};
                                                     }});
            out.requiredFields = {"Name"};
            out.exclusive.push_back({{"size", "kind"}, "remake the widget"});
            return out;
        }();
        return language;
    }

    Widget sample() {
        Widget out;
        out.fields = {{"Name", "W1"}, {"Colour", "red"}};
        out.size = 4.5;
        out.kind = "gear";
        return out;
    }

}  // namespace

TEST_CASE("modification: a language's attributes and functions are read and evaluated") {
    const auto predicate = parsePredicate("@size > 4 && twice(@size) == 9 && $(Colour) == 'red' && @kind ~~ 'g.*'", widgets());
    REQUIRE_OK(predicate);
    const auto passed = matches(*predicate, sample(), widgets());
    REQUIRE_OK(passed);
    CHECK(*passed);
    CHECK(calls(*predicate, "twice"));
    CHECK(!calls(*predicate, "connectedNets"));
}

TEST_CASE("modification: what a language lacks is not read") {
    const auto attribute = parsePredicate("@colour == 'red'", widgets());
    REQUIRE(!attribute);
    CHECK(attribute.error().message.find("no attribute @colour") != std::string::npos);
    // Another language's function is not this one's, and the list names this one's own.
    const auto function = parsePredicate("connectedNets() == []", widgets());
    REQUIRE(!function);
    CHECK(function.error().message.find("all, none and twice, besides the operators") != std::string::npos);
    const auto unset = parseTransform("@id = 'x'", widgets());
    REQUIRE(!unset);
    CHECK(unset.error().message.find("@id cannot be set") != std::string::npos);
}

TEST_CASE("modification: a language's rules for transforms hold") {
    const auto made = parseTransform("[@size = twice(@size), Colour = null, Shape = 'round']", widgets());
    REQUIRE_OK(made);
    const auto set = assignments(*made, sample(), widgets());
    REQUIRE_OK(set);
    REQUIRE(set->attributes.size() == 1);
    CHECK(std::get<Number>(set->attributes[0].value).value == 9.0);
    REQUIRE(set->fields.size() == 2);
    CHECK(!set->fields[0].value.has_value());
    CHECK(*set->fields[1].value == "round");

    const auto both = parseTransform("[@size = 1, @kind = 'cog']", widgets());
    REQUIRE(!both);
    CHECK(both.error().message.find("@size and @kind both remake the widget: set one of @size and @kind") != std::string::npos);

    const auto required = parseTransform("Name = null", widgets());
    REQUIRE(!required);
    CHECK(required.error().message.find("Name cannot be reset: every widget has one") != std::string::npos);

    const auto notNull = parseTransform("@kind = null", widgets());
    REQUIRE(!notNull);

    const auto twice = parseTransform("[Colour = 'blue', Colour = 'green']", widgets());
    REQUIRE(!twice);
    CHECK(twice.error().message.find("every change reads the widget as it was") != std::string::npos);
}

TEST_CASE("modification: $NAME is $(NAME) for a one-word name, and @(NAME) is @NAME") {
    const auto bare = parsePredicate("$Colour == 'red' && $$Name == 'W1' && @(size) > 4 && @( kind ) == 'gear' && twice(@(size)) == 9", widgets());
    REQUIRE_OK(bare);
    const auto passed = matches(*bare, sample(), widgets());
    REQUIRE_OK(passed);
    CHECK(*passed);
    // The same expressions as written in full.
    const auto full = parsePredicate("$(Colour) == 'red' && $$(Name) == 'W1' && @size > 4 && @kind == 'gear' && twice(@size) == 9", widgets());
    REQUIRE_OK(full);
    CHECK(*bare == *full);
    // A bare name ends at the first character not in a word.
    const auto joined = parsePredicate("$Colour++'!' == 'red!'", widgets());
    REQUIRE_OK(joined);
    CHECK(*matches(*joined, sample(), widgets()));
    // Set by @(NAME) too.
    const auto set = parseTransform("@(size) = 2", widgets());
    REQUIRE_OK(set);
    CHECK(*set == *parseTransform("@size = 2", widgets()));
    const auto unclosed = parsePredicate("@(size > 4", widgets());
    REQUIRE(!unclosed);
    CHECK(unclosed.error().message.find("expected )") != std::string::npos);
}
