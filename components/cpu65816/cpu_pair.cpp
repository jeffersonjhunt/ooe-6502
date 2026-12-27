/**
 * @file cpu_pair.cpp
 * @brief The dual-816 card's two cores, a whole instruction at a time (cpu_pair.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "cpu_pair.h"

namespace ooe::emu
{
    CpuPair::CpuPair(Cpu65816 &cpu0, Decoder &bus) : cpu0_(cpu0), bus_(bus), cpu1_(bus)
    {
        cpu1_.set_cpu(1);
        cpu1_.idle_to(cpu0_.cycles());
    }

    bool CpuPair::runnable(unsigned n) const
    {
        if (n != 1)
            return cpu0_.state() == Cpu65816::State::Running;
        return started_ && !(bus_.cpu1_control() & NorthBridge::CPU1_PARK) &&
               cpu1_.state() == Cpu65816::State::Running;
    }

    unsigned CpuPair::next() const
    {
        const bool r0 = runnable(0), r1 = runnable(1);
        // The instruction that starts first: CPU 0's cycle n at tick_of(n), CPU 1's CPU1_TICKS later. A cycle is longer
        // than CPU1_TICKS at the OO-2's rate (28 ticks) and every slower one, so that is CPU 0 at or below CPU 1's count.
        if (r0 && r1)
            return cpu0_.cycles() <= cpu1_.cycles() ? 0u : 1u;
        return r1 && !r0 ? 1u : 0u; // neither: CPU 0's idle cycle moves time
    }

    void CpuPair::select(unsigned n)
    {
        if (bus_.cpu() != n)
            bus_.select_cpu(n, core(n).cycles());
    }

    void CpuPair::level(unsigned k, unsigned n)
    {
        if (!runnable(k))
            core(k).idle_to(core(n).cycles());
    }

    void CpuPair::follow_run1()
    {
        if (!(bus_.cpu1_control() & NorthBridge::CPU1_RUN))
        {
            started_ = false; // held in reset from this boundary
            return;
        }
        if (started_)
            return;
        // RUN1 set: CPU 1 out of reset, level with CPU 0; its reset vector is START1 (the bridge's, which sets SEEN).
        started_ = true;
        cpu1_.idle_to(cpu0_.cycles());
        select(1);
        cpu1_.reset();
    }

    CpuPair::Turn CpuPair::step()
    {
        follow_run1();
        const unsigned n = next();
        select(n);
        Turn t{n, core(n).step()};
        // Each core's /IRQ after its own instruction, as one CPU's run loop samples it; DMA first, for its count.
        bus_.catch_up_master();
        if (bus_.irq(n))
            core(n).irq();
        const unsigned k = 1 - n;
        if (k == 0 || started_)
        {
            // The other, not stepped: level, and woken from WAI by its line. Parked or held, it isn't woken.
            const bool parked = k == 1 && (bus_.cpu1_control() & NorthBridge::CPU1_PARK);
            if (!parked && core(k).state() == Cpu65816::State::Waiting && bus_.irq(k))
            {
                core(k).idle_to(core(n).cycles());
                select(k);
                core(k).irq();
            }
            else
                level(k, n);
        }
        else
            level(k, n); // CPU 1 held in reset keeps time with CPU 0
        follow_run1();
        return t;
    }

    void CpuPair::reset()
    {
        home();
        started_ = false; // the /RESET cleared CPUCTL: CPU 1 held in reset
        cpu1_.idle_to(cpu0_.cycles());
    }
} // namespace ooe::emu
