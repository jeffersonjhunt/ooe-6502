#pragma once

/**
 * @file terminal.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The host terminal as the machine's keyboard and screen.
 * @version 0.6.0
 * @date 2026-10-19
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Only the host half lives here: raw stdin and stdout. What those mean to
 * the machine (a 6821 keyboard, a serial line, a PS/2 keyboard and an LCD)
 * is the Console (console.h), shared with the tests.
 *
 * Keys are read as they arrive and queued, then offered to the console
 * until it takes each one, so typing ahead or pasting is not lost while
 * the program is busy. An LCD is drawn as a box under the text, redrawn
 * in place when it changes, at most every 20 ms. Text output turns a CR
 * into CR LF, but not a CR LF into two.
 *
 * Ctrl-] is the debugger's key (telnet's escape, and no use to an Apple-1):
 * poll_key() keeps it from the machine. The debugger's prompt reads whole
 * lines in the terminal's original mode, so editing and Ctrl-C work as
 * usual there.
 *
 * Input that is not a terminal (a pipe, a file) works too: stdin is only
 * read when poll() says something is there, so a quiet pipe does not stall
 * the machine, and keys and debugger lines come from one buffer, so a
 * script can type, press Ctrl-] and give commands in one stream. Keys
 * wait in their own queue, apart from the debugger's lines, so a breakpoint
 * hit with keys still queued does not read them as commands. With 1 MB of
 * keys queued it stops reading, so a long file waits for the machine
 * rather than being dropped.
 *
 * A host can see each byte the machine sends (on_output()), before the CR
 * into CR LF, to watch for text (headless.h); input_done() says stdin has
 * ended and the machine has taken every key it brought. hold_input() keeps
 * what stdin brings for the debugger's prompt while the debugger's `wait` or
 * `until` runs the machine, so a script's next commands are not typed.
 *
 * Ctrl-Z puts the terminal back before the process stops and raw again
 * when it continues (resumed() tells the run loop to re-base its clock).
 * restore() is for the app's last resort: signal handlers and a terminate
 * hook, where no destructor will run.
 */

#include <chrono>
#include <csignal>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include <termios.h>

#include "console.h"

namespace ooe::emu
{
    class Terminal
    {
    public:
        static constexpr uint8_t DEBUG_KEY = 0x1D; ///< Ctrl-]

        /// Puts stdin in raw, non-blocking mode; the destructor restores it,
        /// which is why the app returns from main rather than exiting.
        explicit Terminal(Console &console);
        ~Terminal();
        Terminal(const Terminal &) = delete;
        Terminal &operator=(const Terminal &) = delete;

        /**
         * @brief Read pending keystrokes and offer queued ones to the machine
         * @return DEBUG_KEY if it was pressed (it is not queued), else the
         *         last key read, or 0 for none
         */
        uint8_t poll_key();

        /// Print what the machine sent, and the LCD if it changed.
        void update_screen();

        /// Print `prompt` and read one line in the original (cooked) mode.
        /// `stop` is the flag a quit signal's handler sets: it is checked with
        /// signals blocked and the wait unblocks them, so a signal that lands
        /// between the prompt and the wait still ends it.
        /// @return false at end of input or once `stop` is set
        bool read_line(const char *prompt, std::string &line, const volatile std::sig_atomic_t &stop);
        /// Print debugger output.
        void write(const std::string &text);
        /// Called with each byte the machine sends, as update_screen() prints it.
        void on_output(std::function<void(uint8_t)> f) { output_ = std::move(f); }
        /// stdin has ended, and the machine has taken every key it brought.
        bool input_done() const { return eof_ && input_.empty() && keys_.empty(); }
        /// While held, what stdin brings waits for the debugger's prompt instead of going to the machine as keys
        /// (the debugger's `wait` and `until`, so a script's next commands wait for the stop). Keys already queued
        /// are still offered.
        void hold_input(bool hold) { held_ = hold; }

        /// True once after the process continues from a stop (Ctrl-Z, SIGSTOP).
        static bool resumed();
        /// Put the terminal back as it was. Async-signal-safe.
        static void restore();

    private:
        void draw_lcd();
        /// Read what stdin has into input_; with `stop`, block for it.
        /// @return false at end of input, or once `*stop` is set
        bool fill(const volatile std::sig_atomic_t *stop);
        /// Block until stdin is readable or `stop` is set (then false).
        static bool wait_input(const volatile std::sig_atomic_t &stop);

        Console &console_;
        struct termios saved_{};
        bool restore_{false};
        std::string input_; ///< read but not yet a key, or after a Ctrl-]
        bool eof_{false};
        std::deque<uint8_t> keys_; ///< keys the machine has yet to take
        bool last_cr_{false};
        std::function<void(uint8_t)> output_;
        bool held_{false};
        std::vector<std::string> lcd_rows_;
        bool lcd_dirty_{false};
        bool lcd_on_screen_{false}; ///< the box is the last thing printed
        std::chrono::steady_clock::time_point lcd_drawn_{};
    };
} // namespace ooe::emu
