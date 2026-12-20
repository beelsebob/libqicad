/// @file
/// The keys and screen of the tool's full-screen menus: see Terminal.hpp.
#include "Terminal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <string_view>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/select.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace qicad::tool {

    // --- keys -------------------------------------------------------------------------

    namespace {

        /// How long to wait after an escape for the rest of a sequence, before
        /// taking it as the Escape key.
        constexpr int escapeWait = 50;

        Key key(Key::Kind kind) {
            return Key{kind, {}};
        }

    }  // namespace

    int ByteKeys::byte(int milliseconds) {
        if (!_pending.empty()) {
            const int out = _pending.front();
            _pending.erase(_pending.begin());
            return out;
        }
        return read(milliseconds);
    }

    std::optional<Key> ByteKeys::next() {
        while (true) {
            const int c = byte(-1);
            if (c == ended) {
                return std::nullopt;
            }
            if (c == timedOut) {
                continue;
            }
            switch (c) {
                case '\r':
                case '\n':
                    return key(Key::Kind::Enter);
                case 0x7f:
                case 0x08:
                    return key(Key::Kind::Backspace);
                case '\t':
                    return key(Key::Kind::Tab);
                case 0x03:
                    return key(Key::Kind::Interrupt);
                case 0x0c:
                    return key(Key::Kind::Redraw);
                default:
                    break;
            }
            if (c == 0x1b) {
                const int introducer = byte(escapeWait);
                if (introducer != '[' && introducer != 'O') {
                    if (introducer >= 0) {
                        _pending.insert(_pending.begin(), introducer);
                    }
                    return key(Key::Kind::Escape);
                }
                // CSI or SS3: parameters, then a final byte.
                std::string parameters;
                int final = byte(escapeWait);
                while (final >= 0x20 && final < 0x40) {
                    parameters.push_back(static_cast<char>(final));
                    final = byte(escapeWait);
                }
                if (final < 0) {
                    return key(Key::Kind::Escape);
                }
                const std::string_view first = std::string_view(parameters).substr(0, parameters.find(';'));
                switch (final) {
                    case 'A':
                        return key(Key::Kind::Up);
                    case 'B':
                        return key(Key::Kind::Down);
                    case 'C':
                        return key(Key::Kind::Right);
                    case 'D':
                        return key(Key::Kind::Left);
                    case 'H':
                        return key(Key::Kind::Home);
                    case 'F':
                        return key(Key::Kind::End);
                    case '~':
                        if (first == "1" || first == "7") {
                            return key(Key::Kind::Home);
                        }
                        if (first == "4" || first == "8") {
                            return key(Key::Kind::End);
                        }
                        if (first == "3") {
                            return key(Key::Kind::Delete);
                        }
                        if (first == "5") {
                            return key(Key::Kind::PageUp);
                        }
                        if (first == "6") {
                            return key(Key::Kind::PageDown);
                        }
                        break;
                    default:
                        break;
                }
                continue;  // a key the menu has no use for
            }
            if (c < 0x20) {
                continue;
            }
            // A character, in however many bytes UTF-8 gives it.
            std::string text(1, static_cast<char>(c));
            const int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
            for (int i = 0; i < more; ++i) {
                const int continuation = byte(escapeWait);
                if (continuation < 0) {
                    break;
                }
                text.push_back(static_cast<char>(continuation));
            }
            return Key{Key::Kind::Text, std::move(text)};
        }
    }

    int ScriptedKeys::read(int /*milliseconds*/) {
        return _at < _bytes.size() ? static_cast<unsigned char>(_bytes[_at++]) : ended;
    }

    // --- the terminal -----------------------------------------------------------------

    namespace {

        /// Whether the terminal draws any colour, rather than 256 of them.
        bool trueColour() {
            const char* colourTerm = std::getenv("COLORTERM");
            const std::string_view says = colourTerm ? colourTerm : "";
            return says == "truecolor" || says == "24bit";
        }

        /// The nearest of the terminal's 256 colours to `rgb`.
        int nearest256(Rgb rgb) {
            const auto level = [](int v) { return v < 48 ? 0 : v < 115 ? 1 : (v - 35) / 40; };
            const int r = level(rgb.red);
            const int g = level(rgb.green);
            const int b = level(rgb.blue);
            constexpr std::array<int, 6> steps = {0, 95, 135, 175, 215, 255};
            const int cube = 16 + 36 * r + 6 * g + b;
            const int average = (rgb.red + rgb.green + rgb.blue) / 3;
            const int greyIndex = average > 238 ? 23 : std::max(0, (average - 3) / 10);
            const int greyLevel = 8 + 10 * greyIndex;
            const auto distance = [&](int cr, int cg, int cb) { return (cr - rgb.red) * (cr - rgb.red) + (cg - rgb.green) * (cg - rgb.green) + (cb - rgb.blue) * (cb - rgb.blue); };
            return distance(greyLevel, greyLevel, greyLevel) < distance(steps[static_cast<std::size_t>(r)], steps[static_cast<std::size_t>(g)], steps[static_cast<std::size_t>(b)]) ? 232 + greyIndex : cube;
        }

        std::string styleCode(const SpanStyle& style, bool full) {
            std::string out = "\x1b[0";
            if (style.bold) {
                out += ";1";
            }
            if (style.underline) {
                out += ";4";
            }
            if (style.reverse) {
                out += ";7";
            }
            const auto colour = [&](int base, const Rgb& rgb) {
                return full ? std::format(";{};2;{};{};{}", base, rgb.red, rgb.green, rgb.blue) : std::format(";{};5;{}", base, nearest256(rgb));
            };
            if (style.foreground) {
                out += colour(38, *style.foreground);
            }
            if (style.background) {
                out += colour(48, *style.background);
            }
            return out + "m";
        }

        /// Taking the terminal's alternate screen and hiding its cursor, and back.
        constexpr std::string_view enterScreen = "\x1b[?1049h\x1b[?25l\x1b[H\x1b[2J";
        constexpr std::string_view leaveScreen = "\x1b[0m\x1b[?25h\x1b[?1049l";

    }  // namespace

#if defined(_WIN32)

    struct MenuTerminal::State {
        HANDLE input = INVALID_HANDLE_VALUE;
        HANDLE output = INVALID_HANDLE_VALUE;
        DWORD inputMode = 0;
        DWORD outputMode = 0;
        UINT codePage = 0;
        std::string pending;  ///< Bytes of keys read and not yet taken.
        wchar_t highSurrogate = 0;
    };

    Result<std::unique_ptr<MenuTerminal>> MenuTerminal::open() {
        auto state = std::make_unique<State>();
        state->input = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        state->output = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (state->input == INVALID_HANDLE_VALUE || state->output == INVALID_HANDLE_VALUE || !GetConsoleMode(state->input, &state->inputMode) ||
            !GetConsoleMode(state->output, &state->outputMode)) {
            if (state->input != INVALID_HANDLE_VALUE) {
                CloseHandle(state->input);
            }
            if (state->output != INVALID_HANDLE_VALUE) {
                CloseHandle(state->output);
            }
            return std::unexpected(Error{ErrorCode::InvalidArgument, "there is no console to interact in"});
        }
        SetConsoleMode(state->input, ENABLE_WINDOW_INPUT | ENABLE_EXTENDED_FLAGS);
        SetConsoleMode(state->output, state->outputMode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        state->codePage = GetConsoleOutputCP();
        SetConsoleOutputCP(CP_UTF8);
        std::unique_ptr<MenuTerminal> terminal(new MenuTerminal(std::move(state)));
        terminal->write(std::string(enterScreen));
        return terminal;
    }

    MenuTerminal::~MenuTerminal() {
        write(std::string(leaveScreen));
        SetConsoleMode(_state->input, _state->inputMode);
        SetConsoleMode(_state->output, _state->outputMode);
        SetConsoleOutputCP(_state->codePage);
        CloseHandle(_state->input);
        CloseHandle(_state->output);
    }

    int MenuTerminal::read(int milliseconds) {
        while (_state->pending.empty()) {
            const DWORD wait = milliseconds < 0 ? INFINITE : static_cast<DWORD>(milliseconds);
            const DWORD ready = WaitForSingleObject(_state->input, wait);
            if (ready == WAIT_TIMEOUT) {
                return timedOut;
            }
            if (ready != WAIT_OBJECT_0) {
                return ended;
            }
            INPUT_RECORD record{};
            DWORD read = 0;
            if (!ReadConsoleInputW(_state->input, &record, 1, &read)) {
                return ended;
            }
            if (read == 0) {
                continue;
            }
            if (record.EventType == WINDOW_BUFFER_SIZE_EVENT) {
                _state->pending += '\x0c';
                continue;
            }
            if (record.EventType != KEY_EVENT || !record.Event.KeyEvent.bKeyDown) {
                continue;
            }
            const auto& event = record.Event.KeyEvent;
            std::string bytes;
            switch (event.wVirtualKeyCode) {
                case VK_UP:
                    bytes = "\x1b[A";
                    break;
                case VK_DOWN:
                    bytes = "\x1b[B";
                    break;
                case VK_RIGHT:
                    bytes = "\x1b[C";
                    break;
                case VK_LEFT:
                    bytes = "\x1b[D";
                    break;
                case VK_HOME:
                    bytes = "\x1b[H";
                    break;
                case VK_END:
                    bytes = "\x1b[F";
                    break;
                case VK_PRIOR:
                    bytes = "\x1b[5~";
                    break;
                case VK_NEXT:
                    bytes = "\x1b[6~";
                    break;
                case VK_DELETE:
                    bytes = "\x1b[3~";
                    break;
                case VK_ESCAPE:
                    bytes = "\x1b";
                    break;
                case VK_RETURN:
                    bytes = "\r";
                    break;
                case VK_BACK:
                    bytes = "\x7f";
                    break;
                case VK_TAB:
                    bytes = "\t";
                    break;
                default: {
                    const wchar_t c = event.uChar.UnicodeChar;
                    if (c == 0) {
                        break;
                    }
                    if (c >= 0xd800 && c < 0xdc00) {
                        _state->highSurrogate = c;
                        break;
                    }
                    char32_t code = c;
                    if (c >= 0xdc00 && c < 0xe000) {
                        code = 0x10000 + ((static_cast<char32_t>(_state->highSurrogate) - 0xd800) << 10) + (c - 0xdc00);
                    }
                    if (code < 0x80) {
                        bytes += static_cast<char>(code);
                    } else if (code < 0x800) {
                        bytes += static_cast<char>(0xc0 | (code >> 6));
                        bytes += static_cast<char>(0x80 | (code & 0x3f));
                    } else if (code < 0x10000) {
                        bytes += static_cast<char>(0xe0 | (code >> 12));
                        bytes += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
                        bytes += static_cast<char>(0x80 | (code & 0x3f));
                    } else {
                        bytes += static_cast<char>(0xf0 | (code >> 18));
                        bytes += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
                        bytes += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
                        bytes += static_cast<char>(0x80 | (code & 0x3f));
                    }
                }
            }
            for (WORD i = 0; i < std::max<WORD>(event.wRepeatCount, 1); ++i) {
                _state->pending += bytes;
            }
        }
        const int out = static_cast<unsigned char>(_state->pending.front());
        _state->pending.erase(0, 1);
        return out;
    }

    std::optional<Rgb> MenuTerminal::askBackground() {
        return std::nullopt;  // the console does not say; COLORFGBG may
    }

    std::pair<std::size_t, std::size_t> MenuTerminal::size() {
        CONSOLE_SCREEN_BUFFER_INFO info;
        if (GetConsoleScreenBufferInfo(_state->output, &info)) {
            return {static_cast<std::size_t>(info.srWindow.Right - info.srWindow.Left + 1), static_cast<std::size_t>(info.srWindow.Bottom - info.srWindow.Top + 1)};
        }
        return {80, 24};
    }

    void MenuTerminal::write(const std::string& text) {
        std::size_t at = 0;
        while (at < text.size()) {
            DWORD written = 0;
            if (!WriteFile(_state->output, text.data() + at, static_cast<DWORD>(text.size() - at), &written, nullptr) || written == 0) {
                return;
            }
            at += written;
        }
    }

#else

    /// The terminal, and how it was set before.
    struct MenuTerminal::State {
        int descriptor = -1;
        termios was{};
    };

    Result<std::unique_ptr<MenuTerminal>> MenuTerminal::open() {
        auto state = std::make_unique<State>();
        state->descriptor = ::open("/dev/tty", O_RDWR | O_CLOEXEC);
        if (state->descriptor < 0) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "there is no terminal to interact in"});
        }
        if (tcgetattr(state->descriptor, &state->was) != 0) {
            ::close(state->descriptor);
            return std::unexpected(Error{ErrorCode::InvalidArgument, "there is no terminal to interact in"});
        }
        termios raw = state->was;
        raw.c_iflag &= ~static_cast<tcflag_t>(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
        raw.c_lflag &= ~static_cast<tcflag_t>(ECHO | ICANON | IEXTEN | ISIG);
        raw.c_cflag |= CS8;
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        tcsetattr(state->descriptor, TCSAFLUSH, &raw);
        std::unique_ptr<MenuTerminal> terminal(new MenuTerminal(std::move(state)));
        terminal->write(std::string(enterScreen));
        terminal->_background = terminal->askBackground();
        return terminal;
    }

    std::optional<Rgb> MenuTerminal::askBackground() {
        // OSC 11 asks the terminal its background: it answers `ESC ] 11 ; rgb:RRRR/GGGG/BBBB`,
        // ended by BEL or ESC \, or, if it does not know the question, not at all.
        write("\x1b]11;?\x1b\\");
        std::string answer;
        while (answer.size() < 64) {
            const int c = read(200);
            if (c < 0) {
                break;
            }
            if (c == 0x07 || (c == '\\' && answer.ends_with('\x1b'))) {
                break;
            }
            answer.push_back(static_cast<char>(c));
        }
        const std::size_t at = answer.find("rgb:");
        if (at == std::string::npos) {
            return std::nullopt;
        }
        std::array<int, 3> channels{};
        std::size_t from = at + 4;
        for (std::size_t i = 0; i < 3; ++i) {
            const std::size_t end = answer.find_first_of("/\x1b", from);
            const std::string hex = answer.substr(from, end - from);
            if (hex.empty() || hex.size() > 4 || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
                return std::nullopt;
            }
            // 1 to 4 hex digits: scaled to 0-255.
            const double most = std::pow(16.0, static_cast<double>(hex.size())) - 1;
            channels[i] = static_cast<int>(std::lround(std::stoi(hex, nullptr, 16) / most * 255));
            from = end + 1;
        }
        return Rgb{channels[0], channels[1], channels[2]};
    }

    MenuTerminal::~MenuTerminal() {
        write(std::string(leaveScreen));
        tcsetattr(_state->descriptor, TCSAFLUSH, &_state->was);
        ::close(_state->descriptor);
    }

    int MenuTerminal::read(int milliseconds) {
        while (true) {
            // Waiting without end, it looks now and then whether the terminal's size changed.
            // select, as poll does not work on a terminal device on macOS.
            fd_set ready;
            FD_ZERO(&ready);
            FD_SET(_state->descriptor, &ready);
            const int wait = milliseconds < 0 ? 250 : milliseconds;
            timeval timeout{wait / 1000, static_cast<decltype(timeval::tv_usec)>((wait % 1000) * 1000)};
            const int polled = select(_state->descriptor + 1, &ready, nullptr, nullptr, &timeout);
            if (polled < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return ended;
            }
            if (polled == 0) {
                if (milliseconds >= 0) {
                    return timedOut;
                }
                if (size() != _drawnSize) {
                    return 0x0c;
                }
                continue;
            }
            unsigned char c = 0;
            const auto got = ::read(_state->descriptor, &c, 1);
            if (got == 1) {
                return c;
            }
            if (got < 0 && errno == EINTR) {
                continue;
            }
            return ended;
        }
    }

    std::pair<std::size_t, std::size_t> MenuTerminal::size() {
        winsize size{};
        if (ioctl(_state->descriptor, TIOCGWINSZ, &size) == 0 && size.ws_col > 0 && size.ws_row > 0) {
            return {size.ws_col, size.ws_row};
        }
        return {80, 24};
    }

    void MenuTerminal::write(const std::string& text) {
        std::size_t at = 0;
        while (at < text.size()) {
            const auto written = ::write(_state->descriptor, text.data() + at, text.size() - at);
            if (written < 0 && errno == EINTR) {
                continue;
            }
            if (written <= 0) {
                return;
            }
            at += static_cast<std::size_t>(written);
        }
    }

#endif

    MenuTerminal::MenuTerminal(std::unique_ptr<State> state) : _state(std::move(state)) {}

    void MenuTerminal::draw(const std::vector<ScreenLine>& lines, std::optional<std::pair<std::size_t, std::size_t>> cursor) {
        _drawnSize = size();
        static const bool full = trueColour();
        std::string frame = "\x1b[?25l\x1b[H";
        for (std::size_t row = 0; row < lines.size(); ++row) {
            for (const auto& span : lines[row].spans) {
                frame += styleCode(span.style, full);
                frame += span.text;
            }
            frame += "\x1b[0m\x1b[K";
            if (row + 1 < lines.size()) {
                frame += "\r\n";
            }
        }
        if (cursor) {
            frame += std::format("\x1b[{};{}H\x1b[?25h", cursor->first + 1, cursor->second + 1);
        }
        write(frame);
    }

}  // namespace qicad::tool
