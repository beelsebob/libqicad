// Internal: conversion between the model's kept material (comments and
// Unrecognized forms) and S-expression nodes.
#pragma once

#include <string>
#include <utility>
#include <variant>

#include "Detail/SExpression.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

    struct Unrecognized::Form {
        sexpr::Node node;
        std::string name;
    };

}  // namespace qicad

namespace qicad::detail {

    struct UnrecognizedAccess {
        /// Keep a form (an atom or a list; not a comment).
        [[nodiscard]] static Unrecognized make(sexpr::Node node) {
            std::string name = node.isList() ? node.list().head : node.isAtom() ? node.atom().value : std::string();
            return Unrecognized(std::make_shared<const Unrecognized::Form>(Unrecognized::Form{std::move(node), std::move(name)}));
        }

        [[nodiscard]] static const sexpr::Node& node(const Unrecognized& u) noexcept { return u._form->node; }
    };

    [[nodiscard]] inline Unrecognized unrecognized(sexpr::Node node) {
        return UnrecognizedAccess::make(std::move(node));
    }

    [[nodiscard]] inline const sexpr::Node& nodeOf(const Unrecognized& u) noexcept {
        return UnrecognizedAccess::node(u);
    }

    [[nodiscard]] inline sexpr::Node nodeOf(const Comment& c) {
        return sexpr::Node(sexpr::Comment{c.text, {}});
    }

    /// A comment node as a Comment; any other node as an Unrecognized form.
    [[nodiscard]] inline ExtraItem keep(sexpr::Node node) {
        if (node.isComment()) {
            return Comment{node.comment().text};
        }
        return unrecognized(std::move(node));
    }

    /// Kept material of a variant (any variant with Comment and Unrecognized
    /// alternatives), as the node it was read from.
    template <class... Ts>
    [[nodiscard]] sexpr::Node nodeOf(const std::variant<Ts...>& kept) {
        return std::visit(
            [](const auto& v) -> sexpr::Node {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, Comment>) {
                    return nodeOf(v);
                } else if constexpr (std::is_same_v<T, Unrecognized>) {
                    return nodeOf(v);
                } else {
                    return sexpr::Node();
                }
            },
            kept);
    }

    /// Whether a variant holds kept material rather than a typed value.
    template <class... Ts>
    [[nodiscard]] bool isKept(const std::variant<Ts...>& v) noexcept {
        return std::holds_alternative<Comment>(v) || std::holds_alternative<Unrecognized>(v);
    }

    /// Store a node in a variant with Comment and Unrecognized alternatives.
    template <class V>
    [[nodiscard]] V keptAs(sexpr::Node node) {
        if (node.isComment()) {
            return V(Comment{node.comment().text});
        }
        return V(unrecognized(std::move(node)));
    }

}  // namespace qicad::detail
