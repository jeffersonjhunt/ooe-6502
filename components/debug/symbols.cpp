/**
 * @file symbols.cpp
 * @brief ld65 label file reader.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "symbols.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace ooe::emu
{
    bool Symbols::load(const std::string &path, std::string &error)
    {
        std::ifstream in(path);
        if (!in)
        {
            error = path + ": cannot open";
            return false;
        }
        std::string line;
        for (int n = 1; std::getline(in, line); ++n)
        {
            std::istringstream ls(line);
            std::string kind, hex, name, extra;
            if (!(ls >> kind))
                continue; // blank
            char *end = nullptr;
            const unsigned long addr = (ls >> hex) ? std::strtoul(hex.c_str(), &end, 16) : 0;
            if (kind != "al" || !end || *end != '\0' || addr > 0xFFFFFF || !(ls >> name) || name.size() < 2 ||
                name[0] != '.' || (ls >> extra))
            {
                error = path + ":" + std::to_string(n) + ": expected 'al <hex address> .<name>'";
                return false;
            }
            add(name.substr(1), static_cast<uint32_t>(addr));
        }
        return true;
    }

    void Symbols::add(const std::string &name, uint32_t addr)
    {
        if (!by_name_.emplace(name, addr).second)
            return;
        by_addr_.emplace(addr, name);
    }

    bool Symbols::find(const std::string &name, uint16_t &addr) const
    {
        uint32_t a = 0;
        if (!find_long(name, a) || a > 0xFFFF)
            return false;
        addr = static_cast<uint16_t>(a);
        return true;
    }

    bool Symbols::find_long(const std::string &name, uint32_t &addr) const
    {
        const auto it = by_name_.find(name);
        if (it == by_name_.end())
            return false;
        addr = it->second;
        return true;
    }

    const std::string *Symbols::name_at_long(uint32_t addr) const
    {
        const auto it = by_addr_.find(addr);
        return it == by_addr_.end() ? nullptr : &it->second;
    }

    bool resolve_long(const Symbols &symbols, const std::string &text, uint32_t &addr)
    {
        if (!text.empty() && text[0] != '$' && symbols.find_long(text, addr))
            return true;
        std::string hex = !text.empty() && text[0] == '$' ? text.substr(1) : text;
        size_t digits = 6;
        if (const size_t colon = hex.find(':'); colon != std::string::npos)
        {
            if (colon == 0 || colon > 2 || hex.size() - colon - 1 == 0 || hex.size() - colon - 1 > 4)
                return false;
            hex = hex.substr(0, colon) + std::string(4 - (hex.size() - colon - 1), '0') + hex.substr(colon + 1);
            digits = 6;
        }
        if (hex.empty() || hex.size() > digits || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
            return false;
        addr = static_cast<uint32_t>(std::strtoul(hex.c_str(), nullptr, 16));
        return true;
    }
} // namespace ooe::emu
