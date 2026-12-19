/// @file
/// The keys and screen of the tool's full-screen menus (the settings menu of
/// SettingsMenu.hpp, the footprint assigner of FootprintAssigner.hpp): keys
/// read from a KeySource and lines drawn on a Screen, so that a menu can be
/// driven by a script as well as by the terminal (MenuTerminal).
#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"

namespace qicad::tool {

    /// A key pressed.
    struct Key {
        /// Which key it is.
        enum class Kind {
            Text,  ///< A character, in `text`.
            Up,
            Down,
            Left,
            Right,
            Home,
            End,
            PageUp,
            PageDown,
            Enter,
            Escape,
            Backspace,
            Delete,
            Tab,
            Interrupt,  ///< Ctrl-C.
            Redraw,     ///< Ctrl-L, or the terminal's size changed.
        };
        Kind kind = Kind::Text;
        std::string text;  ///< One character, in UTF-8.

        friend bool operator==(const Key&, const Key&) = default;
    };

    /// Where the menu's keys come from.
    class KeySource {
    public:
        virtual ~KeySource() = default;
        /// The next key; none at the end of input.
        virtual std::optional<Key> next() = 0;
    };

    /// Keys from the bytes a terminal sends: characters in UTF-8, and VT
    /// escape sequences for the others.
    class ByteKeys : public KeySource {
    public:
        /// No byte arrived in time, for read().
        static constexpr int timedOut = -1;
        /// There are no more, for read().
        static constexpr int ended = -2;

        std::optional<Key> next() override;

    protected:
        /// The next byte, waiting for it at most `milliseconds` when that is
        /// not negative; else timedOut or ended.
        virtual int read(int milliseconds) = 0;

    private:
        /// The next byte, waiting at most `milliseconds` for it; below 0 when none comes.
        int byte(int milliseconds);
        std::vector<int> _pending;
    };

    /// Keys from a string of the bytes a terminal would send, for scripts.
    class ScriptedKeys : public ByteKeys {
    public:
        /// Keys whose bytes are `bytes`, as a terminal sends them.
        explicit ScriptedKeys(std::string bytes) : _bytes(std::move(bytes)) {}

    protected:
        int read(int milliseconds) override;

    private:
        std::string _bytes;
        std::size_t _at = 0;
    };

    /// A colour of the screen's text or background.
    struct Rgb {
        int red = 0;
        int green = 0;
        int blue = 0;

        friend bool operator==(const Rgb&, const Rgb&) = default;
    };

    /// How a span of a line is drawn.
    struct SpanStyle {
        std::optional<Rgb> foreground;  ///< None: the terminal's own.
        std::optional<Rgb> background;
        bool bold = false;
        bool reverse = false;
        bool underline = false;

        friend bool operator==(const SpanStyle&, const SpanStyle&) = default;
    };

    /// Text of a line, drawn one way.
    struct Span {
        std::string text;
        SpanStyle style;
    };

    /// A line of the screen.
    struct ScreenLine {
        std::vector<Span> spans;
        /// The line selected in a list (as it is drawn: for scripts).
        bool selected = false;

        /// The text of the line, its spans joined.
        [[nodiscard]] std::string text() const {
            std::string out;
            for (const auto& span : spans) {
                out += span.text;
            }
            return out;
        }
    };

    /// Where the menu is drawn.
    class Screen {
    public:
        virtual ~Screen() = default;
        /// Its width and height, in characters.
        [[nodiscard]] virtual std::pair<std::size_t, std::size_t> size() = 0;
        /// Shows `lines`, which fit it, and the cursor at `cursor` (row and
        /// column, from 0), or none.
        virtual void draw(const std::vector<ScreenLine>& lines, std::optional<std::pair<std::size_t, std::size_t>> cursor) = 0;
        /// Its background colour, where it says; none where it does not.
        [[nodiscard]] virtual std::optional<Rgb> background() { return std::nullopt; }
    };

    /// The terminal, taken over for the menu while this exists: keys read
    /// as typed, and the menu drawn on its alternate screen.
    class MenuTerminal : public ByteKeys, public Screen {
    public:
        /// Fails when there is no terminal.
        static Result<std::unique_ptr<MenuTerminal>> open();

        ~MenuTerminal() override;
        MenuTerminal(const MenuTerminal&) = delete;
        MenuTerminal& operator=(const MenuTerminal&) = delete;

        std::pair<std::size_t, std::size_t> size() override;
        void draw(const std::vector<ScreenLine>& lines, std::optional<std::pair<std::size_t, std::size_t>> cursor) override;
        std::optional<Rgb> background() override { return _background; }

    protected:
        int read(int milliseconds) override;

    private:
        struct State;
        /// A terminal open as `state`.
        explicit MenuTerminal(std::unique_ptr<State> state);
        /// Writes `text` to the terminal.
        void write(const std::string& text);
        std::unique_ptr<State> _state;
        std::pair<std::size_t, std::size_t> _drawnSize{};
        std::optional<Rgb> _background;
        /// Asks the terminal its background colour.
        std::optional<Rgb> askBackground();
    };

}  // namespace qicad::tool
