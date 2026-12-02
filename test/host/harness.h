#pragma once

/**
 * @file harness.h
 * @brief Minimal assertion harness for the host tests.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Sixty lines instead of a dependency. doctest or Catch2 would both be fine
 * choices, but each is a vendored ~10k-line header or a network fetch at
 * configure time, and neither buys anything at this scale: CTest already
 * supplies discovery, parallelism and reporting, so all that is missing is
 * CHECK.
 *
 * Failures do not abort. A run reports every failing assertion in one pass,
 * which matters when a schema change breaks thirty round-trips and you want
 * the shape of the breakage rather than the first instance of it.
 *
 * Usage:
 * @code
 *   TEST(name_of_thing) { CHECK_EQ(a, b); }
 *   int main() { return ooe::test::run_all(); }
 * @endcode
 *
 * Copied from pinled (firmware/test/host/harness.h) so both projects read the
 * same; a fix to one belongs in both.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

/// The machine loader's test-only CPU override (machine.cpp), weak so a suite without the loader links too.
extern "C" uint64_t ooe_emu_test_cpu_ticks __attribute__((weak));

namespace ooe::test
{
    struct Case
    {
        const char *name;
        void (*fn)();
    };

    inline std::vector<Case> &registry()
    {
        static std::vector<Case> r;
        return r;
    }

    inline int &failures()
    {
        static int f = 0;
        return f;
    }

    inline const char *&current()
    {
        static const char *c = "";
        return c;
    }

    struct Registrar
    {
        Registrar(const char *name, void (*fn)())
        {
            registry().push_back({name, fn});
        }
    };

    inline void fail(const char *file, int line, const std::string &what)
    {
        std::printf("  FAIL %s:%d\n       %s\n", file, line, what.c_str());
        ++failures();
    }

    /// Render a value for a failure message without requiring operator<<.
    template <typename T>
    inline std::string show(const T &v)
    {
        if constexpr (std::is_same_v<T, bool>)
            return v ? "true" : "false";
        else if constexpr (std::is_enum_v<T>)
            return std::to_string(static_cast<long long>(v));
        else if constexpr (std::is_integral_v<T>)
            return std::to_string(v);
        else
            return "<value>";
    }

    inline std::string show(const char *v) { return v ? std::string("\"") + v + "\"" : "null"; }
    inline std::string show(const std::string &v) { return "\"" + v + "\""; }

    /// The names in a comma-separated list.
    inline std::vector<std::string> case_names(const char *list)
    {
        std::vector<std::string> out;
        std::string cur;
        for (const char *p = list;; ++p)
        {
            if (*p == ',' || *p == '\0')
            {
                if (!cur.empty())
                    out.push_back(cur);
                cur.clear();
                if (*p == '\0')
                    break;
            }
            else
                cur += *p;
        }
        return out;
    }

    /// The cases this run is to take, from the environment, so one binary can be several CTest entries
    /// (a variable set empty is as one unset):
    ///   OOE_TEST_CASES=a,b    only those cases;
    ///   OOE_TEST_EXCEPT=a,b   every case but those;
    ///   OOE_TEST_SHARD=K/N    of what is left, the cases whose place in the registry, counted from 0, is
    ///                         K-1 modulo N (every case in exactly one of 1/N ... N/N).
    /// A name that is no case is an error, so a renamed case can't drop out of a split unseen. Called by
    /// run_all(); the registry is trimmed to the selection, so a main() that compares a count with
    /// registry().size() after run_all() still can. Returns false, having said why, on an error.
    inline bool select_cases()
    {
        for (const char *var : {"OOE_TEST_CASES", "OOE_TEST_EXCEPT"})
        {
            const char *list = std::getenv(var);
            if (list == nullptr || *list == '\0')
                continue;
            const bool only = std::strcmp(var, "OOE_TEST_CASES") == 0;
            const auto names = case_names(list);
            for (const auto &n : names)
            {
                bool found = false;
                for (const auto &c : registry())
                    found = found || n == c.name;
                if (!found)
                {
                    std::printf("%s: %s is no case of this suite's\n", var, n.c_str());
                    return false;
                }
            }
            std::vector<Case> kept;
            for (const auto &c : registry())
            {
                bool named = false;
                for (const auto &n : names)
                    named = named || n == c.name;
                if (named == only)
                    kept.push_back(c);
            }
            registry() = kept;
        }
        const char *shard = std::getenv("OOE_TEST_SHARD");
        if (shard == nullptr || *shard == '\0')
            return true;
        unsigned k = 0, n = 0;
        char tail = 0;
        if (std::sscanf(shard, "%u/%u%c", &k, &n, &tail) != 2 || n == 0 || k == 0 || k > n)
        {
            std::printf("OOE_TEST_SHARD=%s: want K/N with 1 <= K <= N\n", shard);
            return false;
        }
        std::vector<Case> kept;
        for (std::size_t i = 0; i < registry().size(); ++i)
            if (i % n == k - 1)
                kept.push_back(registry()[i]);
        registry() = kept;
        return true;
    }

    /// The clock proof's switch (EMU_TEST_CPU_TICKS, never a tier) is set: backplane machines don't run at their
    /// file's clock.
    inline bool clock_switched()
    {
        const char *t = std::getenv("EMU_TEST_CPU_TICKS");
        return t != nullptr && std::strtoull(t, nullptr, 10) != 0;
    }

    /// What a suite's cases are for: any clock (the default: their figures follow the machine's rate), or only
    /// the machine file's (8.18 MHz) by design: the ROM's own timing, or the clock's figures pinned. A file-clock
    /// suite skips itself (CTest's 77) under the clock proof's switch; a single such case says
    /// FILE_CLOCK_ONLY() first.
    enum class Clocks
    {
        any,
        file_only,
    };

    /// Runs the cases select_cases() keeps; with OOE_TEST_LIST set, prints their names instead, one a line
    /// after "case ", and runs none. test/host/check_split.py reads that, to hold a split suite's CTest
    /// entries to every case. `clocks`: Clocks::file_only skips the suite under the clock proof's switch.
    inline int run_all(Clocks clocks = Clocks::any)
    {
        if (!select_cases())
            return 2;
        if (const char *list = std::getenv("OOE_TEST_LIST"); list != nullptr && *list != '\0')
        {
            for (const auto &c : registry())
                std::printf("case %s\n", c.name);
            return 0;
        }
        // The clock proof (never a tier): EMU_TEST_CPU_TICKS=40 or 28 runs every backplane machine's CPU at
        // 7.16 or 10.23 MHz in place of its file's clock.
        if (clocks == Clocks::file_only && clock_switched())
        {
            std::printf("SKIP: the machine file's clock only (EMU_TEST_CPU_TICKS is set)\n");
            return 77; // CTest's SKIP_RETURN_CODE (test_support.h's SKIP)
        }
        if (const char *t = std::getenv("EMU_TEST_CPU_TICKS"); t != nullptr && *t != '\0' && &ooe_emu_test_cpu_ticks)
            ooe_emu_test_cpu_ticks = std::strtoull(t, nullptr, 10);
        int failed_cases = 0;
        for (const auto &c : registry())
        {
            const int before = failures();
            current() = c.name;
            c.fn();
            const bool ok = failures() == before;
            std::printf("%s %s\n", ok ? "  ok  " : "NOT OK", c.name);
            if (!ok)
                ++failed_cases;
        }
        std::printf("\n%zu cases, %d failed assertion(s) in %d case(s)\n",
                    registry().size(), failures(), failed_cases);
        return failed_cases == 0 ? 0 : 1;
    }
} // namespace ooe::test

#define TEST(name)                                                       \
    static void test_##name();                                           \
    static ::ooe::test::Registrar reg_##name(#name, &test_##name);       \
    static void test_##name()

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr))                                                     \
            ::ooe::test::fail(__FILE__, __LINE__, "expected: " #expr);   \
    } while (0)

#define CHECK_EQ(a, b)                                                   \
    do {                                                                 \
        const auto _a = (a);                                             \
        const auto _b = (b);                                             \
        if (!(_a == _b))                                                 \
            ::ooe::test::fail(__FILE__, __LINE__,                        \
                              std::string(#a " == " #b "  (got ") +      \
                                  ::ooe::test::show(_a) + ", want " +    \
                                  ::ooe::test::show(_b) + ")");          \
    } while (0)

#define CHECK_NE(a, b)                                                   \
    do {                                                                 \
        if ((a) == (b))                                                  \
            ::ooe::test::fail(__FILE__, __LINE__, #a " != " #b);         \
    } while (0)

/// First in a case whose figures are the machine file's clock's by design (the ROM's timing at 8.18 MHz): under
/// the clock proof's switch it says so and ends the case, which counts as passed.
#define FILE_CLOCK_ONLY()                                                \
    do {                                                                 \
        if (::ooe::test::clock_switched())                               \
        {                                                                \
            std::printf("  skipped: the machine file's clock only\n");  \
            return;                                                      \
        }                                                                \
    } while (0)

/// Like CHECK, but abandons the rest of THIS case (other cases still run).
///
/// Not aborting is the right default and stays the default — but it means a
/// test that keeps going after a failed assertion may dereference the pointer
/// the assertion was about. One clear failure beats a segfault that takes the
/// remaining cases with it and reports nothing. Use it for the precondition an
/// assertion below would crash on, not as a stricter CHECK.
#define REQUIRE(expr)                                                    \
    do {                                                                 \
        if (!(expr)) {                                                   \
            ::ooe::test::fail(__FILE__, __LINE__, "required: " #expr);   \
            return;                                                      \
        }                                                                \
    } while (0)
