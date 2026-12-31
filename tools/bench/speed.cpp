/**
 * @file speed.cpp
 * @brief A measurement, not a test (issue 130): the OO-2's native MHz on a RAM loop, by case, with kit oo2/0.15.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * usage: speed KIT CASE, CASE one of r5, r6 (one CPU, DMA revision 4 or the north bridge's revision 6 and DMA 5),
 * off, held, wai, busy (the dual-816's CPU 1: switch off, fitted and never started, started in WAI, both busy).
 * It prints "CASE MHz": emulated cycles over the host's time for 300 frames (FRAMES), after two to settle. The
 * machine files it writes go to $MDIR (default /tmp). Reported, never pinned.
 */
#include "ooe/test_api.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
using namespace ooe::emu;
static std::string kit;
static std::string machine(bool rev6, bool cpu1_line) {
    std::ifstream in(kit + "/oo-2.machine"); std::stringstream ss; ss << in.rdbuf(); std::string t = ss.str();
    auto rep = [&](const std::string &a, const std::string &b) { auto p = t.find(a); if (p == std::string::npos) { std::printf("no %s\n", a.c_str()); exit(1);} t.replace(p, a.size(), b); };
    rep("name=flash  bios.rom", "name=flash  " + kit + "/bios.rom");
    rep("northbridge  oo2  rng_chip=locked", rev6 ? "northbridge  oo2  rev=6  bootsel  rng_chip=locked" : "northbridge  oo2  bootsel  rng_chip=locked");
    if (rev6) rep("name=dma  irq  rev=4", "name=dma  irq  rev=5");
    if (cpu1_line) rep("cpu          w65c816s\n", std::string("cpu          w65c816s\ncpu          w65c816s  name=cpu1") + (getenv("LOCK") ? std::string("  lock=") + getenv("LOCK") : std::string()) + "\n");
    std::string p = std::string(getenv("MDIR") ? getenv("MDIR") : "/tmp") + "/" + (getenv("LOCK") ? getenv("LOCK") : "") + (rev6 ? "r6" : "r5") + (cpu1_line ? "c1" : "") + ".machine";
    std::ofstream(p) << t; return p;
}
static std::vector<uint8_t> loop(unsigned at, unsigned data) {
    auto lo = [](unsigned v) { return uint8_t(v); }; auto hi = [](unsigned v) { return uint8_t(v >> 8); };
    std::vector<uint8_t> v = {0x18,0xfb,0xc2,0x30,0xa2,0xff,0x01,0x9a,0xa9,0,0,0x5b};
    unsigned top = at + v.size(); v.insert(v.end(), {0xa0,0,0}); unsigned inner = at + v.size();
    v.insert(v.end(), {0xb9,lo(data),hi(data),0x69,1,0,0x99,lo(data),hi(data)});
    v.insert(v.end(), {0xee,lo(data+0x100),hi(data+0x100)});
    unsigned sub = at + v.size() + 12;
    v.insert(v.end(), {0x20,lo(sub),hi(sub),0xc8,0xc8,0xc0,0x40,0});
    v.push_back(0xd0); v.push_back(lo(inner - (at + v.size() + 1)));
    v.push_back(0x80); v.push_back(lo(top - (at + v.size() + 1)));
    v.insert(v.end(), {0xa5,0x10,0x60});
    return v;
}
// mode: 0 plain; 1 switch on, never started; 2 started, parked; 3 started, WAI; 4 both busy
struct Null : CycleObserver { uint64_t n = 0; void on_cycle(const BusCycle &c) override { n += c.status; } };
static bool observe = false;
static double run(bool rev6, bool line, bool on, int mode) {
    ooe::test_api::Rig rig; Null obs; if (observe) rig.set_observer(&obs);
#ifdef BRANCH
    rig.set_cpu1(on);
#else
    (void)on;
#endif
    if (!rig.load(machine(rev6, line))) { std::printf("%s\n", rig.error().c_str()); exit(1); }
    std::vector<uint8_t> c0;
    auto st = [&](uint32_t a, uint8_t n) { c0.insert(c0.end(), {0xA9, n, 0x8F, uint8_t(a), uint8_t(a >> 8), uint8_t(a >> 16)}); };
    if (mode >= 2) { st(0xF8D042, 0x00); st(0xF8D043, 0x30); st(0xF8D041, mode == 2 ? 0x03 : 0x01); }
    c0.insert(c0.end(), {0x4C, 0x00, 0x40});
    rig.write_physical(0x2000, c0);
    rig.write_physical(0x4000, loop(0x4000, 0x6000));
    if (mode == 4) rig.write_physical(0x3000, loop(0x3000, 0x7000));
    else rig.write_physical(0x3000, {0x18, 0xFB, 0x78, 0xCB, 0x80, 0xFD}); // clc xce sei; wai; bra wai
    rig.write_physical(0xFFFC, {0, 0x20});
    rig.session().start();
    rig.run_for(ooe::test::frames(2));
    const uint64_t a = rig.cycles();
    const auto t = std::chrono::steady_clock::now();
    const int nf = getenv("FRAMES") ? atoi(getenv("FRAMES")) : 300; for (int i = 0; i < nf; ++i) rig.run_for(ooe::test::frames(1));
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
    std::fprintf(stderr, "cycles %llu in %.3f s\n", (unsigned long long)(rig.cycles() - a), s);
    return (rig.cycles() - a) / s / 1e6;
}
int main(int argc, char **argv) {
    kit = argv[1]; std::string w = argv[2]; observe = argc > 3;
    double v = 0;
    if (w == "r5") v = run(false, false, false, 0);
    else if (w == "r6") v = run(true, false, false, 0);
    else if (w == "off") v = run(true, true, false, 0);
    else if (w == "held") v = run(true, true, true, 1);
    else if (w == "wai") v = run(true, true, true, 3);
    else if (w == "busy") v = run(true, true, true, 4);
    std::printf("%s %.1f\n", w.c_str(), v);
}
