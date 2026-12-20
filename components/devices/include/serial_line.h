#pragma once

/**
 * @file serial_line.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief A serial port's host side, as the console's terminal talks to it.
 * @version 0.1.0
 * @date 2026-11-28
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * What a terminal needs of a serial port, whichever chip it is: bytes in
 * (refused while the port can't take one, so the terminal offers it again),
 * bytes out as the CPU writes them, and whether anyone is listening (DTR).
 * Eater's 6551 (acia6551.h) and the serial card's COM1 (tl16c552a.h) are
 * both one, so console.cpp's terminal serves either.
 *
 * A break (a terminal's Send Break: the line held at space longer than a
 * character) is the port's own to show: the serial card's UART receives it
 * as a 0 byte with LSR's break bit (OODOS 2.14's Break on COM1, oodos issue
 * 174); a port with nothing to show it by drops it.
 */

#include <cstdint>
#include <functional>

namespace ooe::emu
{
    class SerialLine
    {
    public:
        virtual ~SerialLine() = default;
        /// A byte from the host. @return false if the port can't take it now
        virtual bool receive(uint8_t byte) = 0;
        /// Called with each byte the CPU transmits.
        virtual void on_transmit(std::function<void(uint8_t)> f) = 0;
        /// DTR: the port is listening, so a key goes to it.
        virtual bool listening() const = 0;
        /// A break from the host. @return false if the port can't take it now (a port that can't show one: true,
        /// dropped)
        virtual bool receive_break() { return true; }
    };
} // namespace ooe::emu
