/// @file
/// Internal: an ISO 10303-21 (STEP) file read to be copied into another one:
/// its data section's entity instances, each kept as written (less comments
/// and the spaces between tokens) with its references to other instances
/// marked, and the few facts about it that placing a copy needs: the products
/// at the top of its assembly and their shapes, and its length units.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "QiCad/Common.hpp"

namespace qicad::detail::step {

    /// A parameter of an entity instance (ISO 10303-21 §12.2), its `text` the
    /// whole of it as written.
    struct Value {
        /// What a value is.
        enum class Kind {
            /// `#N`.
            Reference,
            /// `(A,B,...)`: `items`.
            List,
            /// `NAME(A)`: a typed parameter, `name` and its `items`.
            Typed,
            /// A string, number, enumeration, binary, `$` or `*`.
            Simple,
        };
        Kind kind = Kind::Simple;
        std::string_view text;
        std::string_view name;
        std::size_t reference = 0;
        std::vector<Value> items;
    };

    /// One `NAME(PARAMETERS)` of an instance: the whole of a simple one, or
    /// a part of a complex one.
    struct Record {
        std::string_view name;
        std::vector<Value> parameters;
    };

    /// The records of an instance's `text` (as Source::Entity holds it): one
    /// for a simple instance, each part for a complex one.  Fails with
    /// ErrorCode::InvalidSyntax.
    [[nodiscard]] Result<std::vector<Record>> records(std::string_view text);

    /// The name of a simple instance's `text` (its keyword); empty for a
    /// complex one.
    [[nodiscard]] std::string_view typeOf(std::string_view text);

    /// A STEP file taken apart into its entities.
    class Source {
    public:
        /// An entity instance `#id=text;`.
        struct Entity {
            std::size_t id = 0;
            /// Its text after `=`, without comments or spaces between tokens.
            std::string text;
            /// Where each reference `#N` in `text` begins.
            std::vector<std::uint32_t> references;
            /// Whether another instance refers to it.
            bool referenced = false;
        };

        /// A product at the top of the file's assembly (a PRODUCT_DEFINITION
        /// no NEXT_ASSEMBLY_USAGE_OCCURRENCE uses), and the representation of
        /// its shape.
        struct Root {
            std::size_t definition = 0;
            std::size_t representation = 0;
            /// Where in the representation's text its list of items closes.
            std::size_t itemsEnd = 0;
            bool itemsEmpty = false;
        };

        /// A representation context with units (GLOBAL_UNIT_ASSIGNED_CONTEXT),
        /// its length unit, and that unit in millimetres when known.
        struct Context {
            std::size_t context = 0;
            std::size_t lengthUnit = 0;
            std::optional<double> millimetres;
        };

        /// Reads the file `text`.  Fails with ErrorCode::InvalidSyntax for
        /// one that is not an ISO 10303-21 exchange structure, has an
        /// instance defined twice, or refers to one it does not define; and
        /// with ErrorCode::InvalidValue for one with no product whose shape
        /// it represents.
        [[nodiscard]] static Result<Source> parse(std::string_view text);

        /// The file's entities, in file order.
        [[nodiscard]] const std::vector<Entity>& entities() const noexcept { return _entities; }
        /// The products at the top of the file's assembly.
        [[nodiscard]] const std::vector<Root>& roots() const noexcept { return _roots; }
        /// The representation contexts of the file.
        [[nodiscard]] const std::vector<Context>& contexts() const noexcept { return _contexts; }

        /// The position in entities() of the instance `#id`, if defined.
        [[nodiscard]] std::optional<std::size_t> indexOf(std::size_t id) const;

        /// The id a reference at `at` in `entity.text` names.
        [[nodiscard]] static std::size_t referenceAt(const Entity& entity, std::uint32_t at);

    private:
        /// Finds the references, the roots and the contexts.
        Result<void> analyse();
        /// The length unit `#unit` in millimetres, if this can tell.
        std::optional<double> millimetres(std::size_t unit, int depth) const;

        std::vector<Entity> _entities;
        std::unordered_map<std::size_t, std::size_t> _index;
        std::vector<Root> _roots;
        std::vector<Context> _contexts;
    };

}  // namespace qicad::detail::step
