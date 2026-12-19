/// @file
/// What is kept as it was read: see Unrecognized.hpp.
#include "QiCad/Unrecognized.hpp"

#include "Detail/Unrecognized.hpp"

namespace qicad {

    const std::string& Unrecognized::name() const noexcept {
        return _form->name;
    }

    std::string Unrecognized::text() const {
        auto text = sexpr::write({_form->node}, sexpr::WriteStyle{.indent = -1, .lineWidth = 0});
        if (!text) {
            return {};
        }
        while (!text->empty() && text->back() == '\n') {
            text->pop_back();
        }
        return *text;
    }

    bool operator==(const Unrecognized& a, const Unrecognized& b) {
        return a._form == b._form || a._form->node == b._form->node;
    }

}  // namespace qicad
