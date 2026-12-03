#pragma once

/**
 * @file symbols.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief Labels from ld65's -Ln output, for the debugger and disassembler.
 * @version 0.6.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * ld65 -Ln writes VICE's label format, one `al <hex address> .<name>` per
 * line. Without debug info that is only the exported symbols; assemble with
 * `ca65 -g` to get every label. Exported names appear twice in that case,
 * which is harmless here.
 *
 * Where several names share an address, name_at() gives the first one
 * loaded. Lookups by name are case sensitive, as in ca65.
 *
 * Addresses are 24 bits (A0-A23), as ld65 writes them for a 65816's
 * program (`al FF1234 .NAME`): find_long() and name_at_long() take them
 * whole. A 6502's labels are all below $10000, so find() and name_at(),
 * the 16-bit ones, are what they were: find() doesn't give a label past
 * $FFFF (it isn't a 6502's address), and name_at() is bank 0's.
 * resolve_long() reads a 24-bit address as the debugger and the Session
 * take one.
 */

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace ooe::emu
{
    class Symbols
    {
    public:
        /**
         * @brief Add every label in an ld65 -Ln file
         * @return false, with `error` as "path:line: why", on the first bad
         *         line; labels before it are kept
         */
        bool load(const std::string &path, std::string &error);

        /// Add one label (A0-A23). A name already present keeps its first address.
        void add(const std::string &name, uint32_t addr);

        /// @return true and set `addr` if `name` is a label below $10000
        bool find(const std::string &name, uint16_t &addr) const;
        /// The label at `addr` (bank 0's), or nullptr.
        const std::string *name_at(uint16_t addr) const { return name_at_long(addr); }
        /// @return true and set `addr` (A0-A23) if `name` is a label
        bool find_long(const std::string &name, uint32_t &addr) const;
        /// The label at the 24-bit `addr`, or nullptr.
        const std::string *name_at_long(uint32_t addr) const;

        size_t size() const { return by_name_.size(); }

    private:
        std::map<std::string, uint32_t> by_name_;
        std::map<uint32_t, std::string> by_addr_;
    };

    /// A 24-bit address as text: a label (which wins over hex), or hex of up to six digits with or without `$`
    /// (`$` forces hex), or a bank and an address, `BB:AAAA` (as the 65816's status line writes the PC).
    /// @return false if it is none of them
    bool resolve_long(const Symbols &symbols, const std::string &text, uint32_t &addr);
} // namespace ooe::emu
