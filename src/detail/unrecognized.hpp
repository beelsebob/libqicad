// Internal: conversion between the model's kept material (comments and
// Unrecognized forms) and S-expression nodes.
#pragma once

#include <string>
#include <utility>
#include <variant>

#include "detail/sexpr.hpp"
#include "kicad/drawing.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    struct Unrecognized::Form {
        sexpr::Node node;
        std::string name;
    };

}  // namespace kicad

namespace kicad::detail {

    struct UnrecognizedAccess {
        /// Keep a form (an atom or a list; not a comment).
        [[nodiscard]] static Unrecognized make(sexpr::Node node) {
            std::string name = node.is_list() ? node.list().head : node.is_atom() ? node.atom().value : std::string();
            return Unrecognized(std::make_shared<const Unrecognized::Form>(Unrecognized::Form{std::move(node), std::move(name)}));
        }

        [[nodiscard]] static const sexpr::Node& node(const Unrecognized& u) noexcept { return u.form_->node; }
    };

    [[nodiscard]] inline Unrecognized unrecognized(sexpr::Node node) {
        return UnrecognizedAccess::make(std::move(node));
    }

    [[nodiscard]] inline const sexpr::Node& node_of(const Unrecognized& u) noexcept {
        return UnrecognizedAccess::node(u);
    }

    [[nodiscard]] inline sexpr::Node node_of(const Comment& c) {
        return sexpr::Node(sexpr::Comment{c.text, {}});
    }

    /// A comment node as a Comment; any other node as an Unrecognized form.
    [[nodiscard]] inline ExtraItem keep(sexpr::Node node) {
        if (node.is_comment()) {
            return Comment{node.comment().text};
        }
        return unrecognized(std::move(node));
    }

    /// Kept material of a variant (any variant with Comment and Unrecognized
    /// alternatives), as the node it was read from.
    template <class... Ts>
    [[nodiscard]] sexpr::Node node_of(const std::variant<Ts...>& kept) {
        return std::visit(
            [](const auto& v) -> sexpr::Node {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, Comment>) {
                    return node_of(v);
                } else if constexpr (std::is_same_v<T, Unrecognized>) {
                    return node_of(v);
                } else {
                    return sexpr::Node();
                }
            },
            kept);
    }

    /// Whether a variant holds kept material rather than a typed value.
    template <class... Ts>
    [[nodiscard]] bool is_kept(const std::variant<Ts...>& v) noexcept {
        return std::holds_alternative<Comment>(v) || std::holds_alternative<Unrecognized>(v);
    }

    /// Store a node in a variant with Comment and Unrecognized alternatives.
    template <class V>
    [[nodiscard]] V kept_as(sexpr::Node node) {
        if (node.is_comment()) {
            return V(Comment{node.comment().text});
        }
        return V(unrecognized(std::move(node)));
    }

}  // namespace kicad::detail
