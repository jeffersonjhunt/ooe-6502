#pragma once

/**
 * @file perf_ledger.h
 * @brief The perf ledger: what a code path costs, recorded and compared, never asserted.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * A suite that measures a cost (cycles a ROM's run takes, frames to a prompt) says so with
 * `perf_record("name", value, "unit")` instead of asserting it. The figure is compared with test/perf.json and
 * the difference printed; nothing fails on it. When code changes a cost, the ledger changes, not a test file:
 * `tools/perf_ledger.py update` reruns the cases that record and rewrites the ledger, and its diff is reviewed
 * like any other (docs/testing.md, "The perf ledger"). What a suite still asserts about time is a budget in
 * time, holding at any clock, each agreed with the owner.
 *
 * The line it prints, `PERF name value unit [case]`, is what the update reads. Under the clock proof's switch
 * (EMU_TEST_CPU_TICKS) the ledger's figures, the machine file's clock's, don't apply: it prints, not compares.
 */

#include "harness.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string>

namespace ooe::test
{
    /// OOE_MEASURE=1: the measurements kept out of the gate (a demo's pixels, say), taken and printed, never checked
    /// (the owner, 2026-12-18). Unset, a suite leaves them out.
    inline bool measuring()
    {
        const char *v = std::getenv("OOE_MEASURE");
        return v != nullptr && std::string(v) == "1";
    }

    /// test/perf.json, beside test/host/ (this header's folder).
    inline std::string perf_ledger_path()
    {
        const std::string here = __FILE__;
        const size_t slash = here.find_last_of('/');
        return (slash == std::string::npos ? std::string(".") : here.substr(0, slash)) + "/../perf.json";
    }

    /// The ledger's figures by name, read once: one entry a line, as tools/perf_ledger.py writes it. Empty if
    /// there is no ledger.
    inline const std::map<std::string, long long> &perf_ledger()
    {
        static const std::map<std::string, long long> ledger = [] {
            std::map<std::string, long long> m;
            std::ifstream in(perf_ledger_path());
            std::string line;
            const std::string NAME = "\"name\": \"", VALUE = "\"value\": ";
            while (std::getline(in, line))
            {
                const size_t n = line.find(NAME), v = line.find(VALUE);
                if (n == std::string::npos || v == std::string::npos)
                    continue;
                const size_t from = n + NAME.size(), to = line.find('"', from);
                if (to != std::string::npos)
                    m[line.substr(from, to - from)] = std::stoll(line.substr(v + VALUE.size()));
            }
            return m;
        }();
        return ledger;
    }

    /// Record what `name` cost this run, in `unit`, against the ledger. Prints; never fails.
    inline void perf_record(const std::string &name, uint64_t value, const char *unit)
    {
        const auto v = static_cast<long long>(value);
        std::printf("  PERF %s %lld %s [%s]: ", name.c_str(), v, unit, current());
        if (clock_switched())
        {
            std::printf("not compared (EMU_TEST_CPU_TICKS is set)\n");
            return;
        }
        const auto &ledger = perf_ledger();
        const auto at = ledger.find(name);
        if (at == ledger.end())
            std::printf("not in the ledger (tools/perf_ledger.py update)\n");
        else if (at->second == v)
            std::printf("as the ledger\n");
        else
            std::printf("the ledger says %lld, %+lld (a change of cost: tools/perf_ledger.py update)\n", at->second,
                        v - at->second);
    }
} // namespace ooe::test
