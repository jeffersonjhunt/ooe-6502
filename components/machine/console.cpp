/**
 * @file console.cpp
 * @brief Consoles for the PIA, a serial line (a 6551, or the serial card's COM1), LCD and PS/2 keyboard.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "console.h"

#include <deque>

#include "acia6551.h"
#include "apple1.h"
#include "hd44780.h"
#include "pia6821.h"
#include "ps2_keyboard.h"
#include "serial_card.h"
#include "serial_line.h"

namespace ooe::emu
{
    namespace
    {
        /// A serial terminal on a serial line (serial_line.h): keys in as bytes, bytes out as text.
        class Serial
        {
        public:
            explicit Serial(SerialLine &line) : line_(line)
            {
                line_.on_transmit([this](uint8_t b) { out_.push_back(b); });
            }
            bool listening() const { return line_.listening(); }
            bool key(uint8_t ascii) { return line_.receive(ascii == '\n' ? '\r' : ascii); } // Enter is CR
            bool line_break() { return line_.receive_break(); }
            bool output(uint8_t &ch)
            {
                if (out_.empty())
                    return false;
                ch = out_.front();
                out_.pop_front();
                return true;
            }

        private:
            SerialLine &line_;
            std::deque<uint8_t> out_;
        };

        class MachineConsole : public Console
        {
        public:
            std::unique_ptr<apple1::Io> apple1;
            std::unique_ptr<Serial> serial;
            const ViaLcd *lcd{nullptr};
            Ps2Keyboard *keyboard{nullptr};

            bool key(uint8_t ascii) override
            {
                // Every listener must be able to take it, or none gets it yet.
                if (apple1)
                    return apple1->key(ascii);
                bool shift = false;
                const bool to_serial = serial && serial->listening();
                // A key with no scan code is no reason to wait for the keyboard.
                const bool to_keyboard =
                    keyboard && keyboard->listening() && Ps2Keyboard::scan_code(ascii, shift) != 0;
                if (to_keyboard && !keyboard->room())
                    return false; // before the serial line takes it, or a retry would send it twice
                if (to_serial && !serial->key(ascii))
                    return false;
                if (to_keyboard)
                    keyboard->key(ascii);
                return true;
            }

            bool line_break() override { return !serial || !serial->listening() || serial->line_break(); }

            bool output(uint8_t &ch) override
            {
                if (apple1)
                    return apple1->output(ch);
                return serial && serial->output(ch);
            }

            void service() override
            {
                if (keyboard)
                    keyboard->service();
            }

            bool display(std::vector<std::string> &rows) override
            {
                if (!lcd || !lcd->lcd().used() || lcd->lcd().version() == shown_)
                    return false;
                shown_ = lcd->lcd().version();
                rows.clear();
                for (unsigned r = 0; r < lcd->lcd().rows(); ++r)
                    rows.push_back(lcd->lcd().line(r));
                return true;
            }

        private:
            uint64_t shown_{0};
        };
    } // namespace

    std::unique_ptr<Console> make_console(Machine &machine, std::string &error)
    {
        auto c = std::make_unique<MachineConsole>();
        if (auto *pia = machine.find_as<Pia6821>(TERMINAL))
            c->apple1 = std::make_unique<apple1::Io>(*pia);
        else if (auto *acia = machine.find_as<Acia6551>(TERMINAL))
            c->serial = std::make_unique<Serial>(*acia);
        else if (machine.find(TERMINAL))
        {
            error = std::string("'") + TERMINAL + "' must be a pia6821 or an acia6551";
            return nullptr;
        }
        else if (SerialCard *card = machine.find<SerialCard>())
            c->serial = std::make_unique<Serial>(card->com(0)); // the serial card's COM1
        c->lcd = machine.find_peripheral<ViaLcd>(LCD);
        c->keyboard = machine.find_peripheral<Ps2Keyboard>(KEYBOARD);
        if (!c->apple1 && !c->serial && !c->lcd)
        {
            error = std::string("the machine has no '") + TERMINAL + "' (pia6821 or acia6551), no serial card and no '" +
                    LCD + "' (hd44780) to talk through";
            return nullptr;
        }
        return c;
    }
} // namespace ooe::emu
