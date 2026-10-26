#include "kicad/unrecognized.hpp"

#include "detail/unrecognized.hpp"

namespace kicad {

    const std::string& Unrecognized::name() const noexcept {
        return form_->name;
    }

    std::string Unrecognized::text() const {
        auto text = sexpr::write({form_->node}, sexpr::WriteStyle{.indent = -1, .line_width = 0});
        if (!text) {
            return {};
        }
        while (!text->empty() && text->back() == '\n') {
            text->pop_back();
        }
        return *text;
    }

    bool operator==(const Unrecognized& a, const Unrecognized& b) {
        return a.form_ == b.form_ || a.form_->node == b.form_->node;
    }

}  // namespace kicad
