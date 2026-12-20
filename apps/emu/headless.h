#pragma once

/**
 * @file headless.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The command-line emulator run by a program: ending on a condition, scripted USB input, screen dumps.
 * @version 0.1.0
 * @date 2026-12-09
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * What a test needs to run a machine without a person at it (the OO-2's SDK runs its programs this way): the run
 * ends on what COM1 prints, on a cycle count or a wall-clock timeout, or when stdin ends, with an exit status that
 * says which; the debugger gains commands that press USB keys and move the mouse, wait in machine time, and dump
 * the screen. The README's "Running headless" is the user's account; this is the mechanism.
 *
 * Ending a run (Options, checked after every slice of the run loop, BasicEmulator::on_slice()):
 *
 * - `until`: COM1's output contains one of these (the bytes as the machine sends them, before the terminal turns
 *   CR into CR LF): the run ends, status 0.
 * - `exit_on`: it contains one of these: the run ends, status STATUS_EXIT_ON. Whichever text is completed first
 *   wins.
 * - `cycles`: the CPU has run this many cycles since power-on; `timeout`: this many seconds of wall-clock time
 *   have passed since the run began; `end_on_eof`: stdin has ended, the machine has taken every key it brought,
 *   and the USB input queued here has all been sent. Each ends the run.
 *
 * The status (status()): 0 for an `until` met; STATUS_EXIT_ON for an `exit_on`; and when the run ends any other way
 * (a limit, end of input, the debugger's `q`, a signal), STATUS_NOT_MET if an `until` was given and never met, else
 * 0, as before.
 *
 * The debugger's commands (main.cpp's add_headless_commands(), on either CPU's debugger):
 *
 *   key [down|up] SPEC...   press and release each key (or only press, or only release); SPEC is MOD+...+KEY
 *   type TEXT               type TEXT on the USB keyboard, US layout, exactly as given whatever Caps Lock is
 *   mouse move DX DY | to X Y | down [B] | up [B] | click [B] | wheel N
 *   wait MS                 run MS milliseconds of machine time, then stop here again
 *   until TEXT              run until COM1 prints TEXT, then stop here again
 *   screen FILE             write the video card's last frame as a PPM
 *   text [FILE]             the OO-2's text layer: show its characters, or write the whole dump (screen_text())
 *
 * `wait` and `until` let the debugger run on, and hold stdin for its prompt meanwhile (Terminal::hold_input()), so
 * a script's next lines wait for the stop rather than being typed; anything else that stops the machine ends them
 * (cancel_stop()).
 *
 * The key, type and mouse commands need a USB card; screen a video card; text the OO-2's. A KEY is a name (a-z,
 * 0-9, enter, esc, backspace, tab, space, f1-f12, up, down, left, right, home, end, pgup, pgdn, insert, delete,
 * capslock, pause and the rest of key_names()), one printable character (shifted where the US layout needs it:
 * `key A` is Shift and a), or a HID usage in hex, `$HH`. A MOD is ctrl, shift, alt or gui (the left ones), or
 * rctrl, rshift, ralt, rgui. Mouse buttons are 1-5 (1 the left, the default); distances decimal.
 *
 * TEXT (type, until, and the command line's --until and --exit-on) takes escapes: \r Return, \n, \t, \e Esc,
 * \\ a backslash, \xHH any byte (unescape()).
 *
 * `type` gives each letter in its own case: its Shift is decided as its turn comes, by the card's Caps Lock light
 * (UsbCard::queue_typed()), so a `key capslock` turns Caps Lock over and the text typed after it is still exact.
 *
 * The USB input is paced as a keyboard and mouse send it, in machine time: keys go to the card's own queue
 * (UsbCard::queue_key(): one change per 8 ms poll, a character waiting until the last is taken), and each mouse
 * change waits until those have all gone and 8 ms after the last change, so a click's press and release are two
 * reports a program can see. Nothing moves while the debugger is stopped: the input is sent as the machine runs on.
 */

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

#include "decoder.h"
#include "dp_video.h"
#include "usb_card.h"

namespace ooe::emu
{
    class Machine;

    /// TEXT's escapes: \r \n \t \e \\ \xHH. @return false (and why) for an unknown or short escape
    bool unescape(const std::string &in, std::string &out, std::string &error);

    /// The OO-2's video card's text, its first text layer that is on, as a file: a heading, then each row's
    /// characters (codes $20-$7E as themselves, any other as '.'), then each row's cells as CCAA (the code and its
    /// attribute, hex) apart by spaces. Empty, with `error` set, when no text layer shows.
    std::string screen_text(const DpVideo &video, std::string &error);
    /// Write `frame` (`width` x `height` pixels of R, G, B, A bytes: the card's frame at its size) as a binary PPM.
    /// @return false if it can't
    bool write_frame_ppm(const uint32_t *frame, unsigned width, unsigned height, const std::string &path);

    class Headless
    {
    public:
        static constexpr int STATUS_EXIT_ON = 3;   ///< an --exit-on text came
        static constexpr int STATUS_NOT_MET = 254; ///< the run ended before any --until text came

        struct Options
        {
            std::vector<std::string> until, exit_on; ///< unescaped already
            uint64_t cycles{0};                      ///< 0: no limit
            double timeout{0};                       ///< seconds; 0: none
            bool end_on_eof{false};
        };

        /// What the run loop should do after a slice.
        enum class Next
        {
            Run,  ///< carry on
            Halt, ///< stop at the debugger's prompt (halt_reason())
            End,  ///< end the run
        };

        /// Borrows the bus (for machine time) and the USB card (nullptr: none).
        Headless(Options options, Decoder &bus, UsbCard *usb);

        /// Each byte the machine sends on COM1 (the Terminal's on_output()).
        void output(uint8_t byte);
        /// After each slice: `cycles` the CPU's since power-on, `input_done` the Terminal's.
        Next poll(uint64_t cycles, bool input_done);
        /// Why poll() said Halt: "wait" or "until".
        const char *halt_reason() const { return halt_reason_; }
        /// The exit status (above), once the run has ended.
        int status() const;

        // The debugger's commands: each returns what to show. `resume` lets the debugger run on (its `r`).
        std::string key(const std::vector<std::string> &args);
        std::string type(const std::string &text);
        std::string mouse(const std::vector<std::string> &args);
        /// `wait MS` and `until TEXT`: true when the command was good and the debugger should run on.
        bool wait(const std::vector<std::string> &args, std::string &reply);
        bool until(const std::string &text, std::string &reply);
        /// The debugger stopped (for whatever reason): a `wait` or `until` still running is done with.
        void cancel_stop()
        {
            wait_until_.reset();
            stop_.set({});
            stop_hit_ = false;
        }

        /// A HID usage and the modifiers it is typed with, for one character of `type`.
        struct Key
        {
            uint8_t usage{0};
            bool shift{false};
        };
        /// The US layout's key for `c`, or usage 0 for none.
        static Key key_of(char c);
        /// The names `key` knows, for its errors and the README: "a-z 0-9 enter ...".
        static std::string key_names();

    private:
        /// Text being watched for in COM1's output: done once a needle ends what has come.
        class Watch
        {
        public:
            void set(std::vector<std::string> needles);
            /// @return the needle `byte` completed, or -1
            int feed(uint8_t byte);
            bool empty() const { return needles_.empty(); }

        private:
            std::vector<std::string> needles_;
            std::string tail_;
            size_t keep_{0};
        };

        /// One change for the USB card, queued until its turn.
        struct Input
        {
            enum Kind : uint8_t
            {
                KEY,
                TYPED,
                BUTTONS,
                MOVE,
                TO,
                WHEEL,
            } kind;
            int a{0}, b{0}; ///< KEY: usage, down; TYPED: usage, shift (a capital); BUTTONS: the buttons; MOVE, TO: x, y; WHEEL: steps
        };
        void send_input();
        bool parse_key(const std::string &spec, std::vector<uint8_t> &mods, uint8_t &usage, std::string &error) const;

        Options options_;
        Decoder &bus_;
        UsbCard *usb_;
        std::chrono::steady_clock::time_point started_;
        Watch ends_;          ///< --until's, then --exit-on's
        int ended_{-1};       ///< the needle that ended it (an index into ends_), or -1
        bool limit_{false};   ///< a limit or end of input ended it
        Watch stop_;          ///< the debugger's `until`
        bool stop_hit_{false};
        std::optional<timebase::Tick> wait_until_; ///< the debugger's `wait`
        const char *halt_reason_{""};
        std::deque<Input> inputs_;
        uint8_t buttons_{0};   ///< the mouse's, as the host holds them
        bool keys_out_{false}; ///< keys went to the card's queue: the next waits until they're sent
        timebase::Tick next_input_{0};
    };
} // namespace ooe::emu
