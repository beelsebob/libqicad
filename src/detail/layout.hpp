// Internal: version-control-friendly writing.
//
// An ordinary save over an existing file keeps that file's layout: the new
// canonical text is merged with the existing text, node by node.  Both texts
// are parsed into span trees (which remember where every node lies in its
// text).  An unchanged node is copied from the existing text byte for byte;
// a changed scalar is replaced in place; a changed list or object is merged
// child by child.  A new node is laid out like the nearest existing sibling
// of the same kind (merged into it, as a changed node would be), or, with no
// such sibling, copied from the canonical text and re-indented to the
// surrounding layout, with the file's newline convention.  Children keep the
// existing file's order, with new ones placed beside their related siblings.
//
// A merge never decides what a document means.  Each candidate is read back
// with the format's own reader and must give exactly the model the canonical
// text gives; otherwise the next candidate is tried (the same merge in the
// canonical order), and finally the canonical text itself is written.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "detail/files.hpp"
#include "detail/sexpr.hpp"
#include "kicad/common.hpp"

namespace kicad::detail::layout {

    enum class Kind {
        Scalar,     ///< An atom, string, number or literal.
        Container,  ///< A list, object, array, object member or whole document.
        Comment,    ///< An S-expression comment line.
    };

    /// A node of a parsed text, by position.
    struct SpanNode {
        Kind kind = Kind::Scalar;
        /// The whole node: [begin, end).
        std::size_t begin = 0;
        std::size_t end = 0;
        /// Containers: the opening part [begin, open_end) (such as `(head`, `{`
        /// or `"key": `) and the closing part [close_begin, end) (such as `)`).
        std::size_t open_end = 0;
        std::size_t close_begin = 0;
        /// What the node is: scalars by value, containers by their opening part.
        std::string key;
        /// Children are aligned within groups of the same group key.
        std::string group;
        /// A scalar that is a number is compared by value.
        std::optional<double> number;
        std::vector<SpanNode> children;
        /// JSON: the offset of the comma before each child after the first.
        std::vector<std::size_t> commas;
        /// Structural hash: equal nodes have equal hashes.
        std::uint64_t hash = 0;
    };

    /// The library tables' S-expressions have a lexical profile of their own (see
    /// library_table.cpp), so their span trees come from their own lexer.
    enum class Syntax {
        Sexpr,
        Json,
        LibraryTable
    };

    struct LayoutSyntax {
        Syntax syntax = Syntax::Sexpr;
        /// S-expressions: the format's lexical options.
        sexpr::ParseOptions sexpr_options{};
        /// S-expressions: `|` is a token of its own inside unquoted atoms (the
        /// board and footprint rule from format 20240706).
        bool split_bars = false;
        /// JSON: whether `//` and `/* */` comments are accepted.
        bool json_comments = false;
    };

    /// The span tree of a whole document: a container whose children are the
    /// top-level nodes (S-expressions) or the root value (JSON).  Nothing when the
    /// text cannot be parsed.
    std::optional<SpanNode> parse_spans(std::string_view text, const LayoutSyntax& syntax);

    /// The S-expression span tree (implemented beside the S-expression parser).
    std::optional<SpanNode> sexpr_spans(std::string_view text, const sexpr::ParseOptions& options, bool split_bars);

    /// The library-table span tree (implemented beside the library-table lexer).
    std::optional<SpanNode> library_table_spans(std::string_view text);

    /// `canonical` laid out like `base`.  With `base_order`, children keep the
    /// order they have in `base`; otherwise the order they have in `canonical`.
    /// Nothing when either text cannot be parsed.
    std::optional<std::string> merge(std::string_view base, std::string_view canonical, const LayoutSyntax& syntax, bool base_order);

    /// A `read` for preserving_text from a format's parse function
    /// `(text, ReadOptions) -> Result<ReadResult<Model>>`: lenient, so that the
    /// comparison does not depend on how strict the write was.
    template <class Parse>
    auto lenient_reader(Parse parse) {
        return [parse](std::string_view text) {
            auto result = parse(text, ReadOptions{.validation = Validation::Lenient});
            using Model = std::decay_t<decltype(result->value)>;
            return result ? std::optional<Model>(std::move(result->value)) : std::optional<Model>();
        };
    }

    /// The lexical profiles the writers use.
    inline LayoutSyntax json_syntax(bool comments) {
        return LayoutSyntax{.syntax = Syntax::Json, .json_comments = comments};
    }

    inline LayoutSyntax sexpr_syntax(const sexpr::ParseOptions& options = {}, bool split_bars = false) {
        return LayoutSyntax{.syntax = Syntax::Sexpr, .sexpr_options = options, .split_bars = split_bars};
    }

    inline LayoutSyntax library_table_syntax() {
        return LayoutSyntax{.syntax = Syntax::LibraryTable};
    }

    /// The text to write to `path` for an ordinary save: `canonical`, laid out
    /// like the file already at `path` when there is one and options do not ask
    /// for normalization.  `read` turns a text into the document's model
    /// (std::optional<Model>, compared with ==); a merged candidate is used only
    /// when it reads as exactly what `canonical` reads as.
    template <class Read>
    std::string preserving_text(const std::filesystem::path& path, std::string canonical, const WriteOptions& options, const LayoutSyntax& syntax,
                                const Read& read) {
        if (options.normalize) {
            return canonical;
        }
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) {
            return canonical;
        }
        auto base = read_file(path);
        if (!base || *base == canonical) {
            return canonical;
        }
        const auto reference = read(std::string_view(canonical));
        if (!reference) {
            return canonical;
        }
        for (const bool base_order : {true, false}) {
            auto candidate = merge(*base, canonical, syntax, base_order);
            if (!candidate) {
                return canonical;
            }
            if (const auto reread = read(std::string_view(*candidate)); reread && *reread == *reference) {
                return std::move(*candidate);
            }
        }
        return canonical;
    }

}  // namespace kicad::detail::layout
