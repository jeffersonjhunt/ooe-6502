/**
 * @file boot_kit.cpp
 * @brief A consumer of ooe-6502's test API, built outside its tree (test_test_api.py): the OO-1 kit to the
 *        BIOS monitor, and driven there, through ooe/test_api.h alone.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 *   boot_kit KIT     (oo1/1.0)    exit 0: every check held; 1: one didn't, said on stdout
 */

#include "ooe/test_api.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace ooe::test_api;

namespace
{
    int failed = 0;

    void check(bool ok, const std::string &what)
    {
        std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
        failed += !ok;
    }

    /// The text the monitor printed for `line` (typed, then waited for `want`), with its output so far.
    bool answers(Rig &rig, const std::string &line, const std::string &want, std::string &out)
    {
        rig.take_output();
        rig.type(line);
        const bool ok = rig.wait_for(want, ms(500));
        out = rig.take_output();
        return ok;
    }
} // namespace

int main(int argc, char **argv)
{
    if (argc != 2)
    {
        std::printf("usage: boot_kit KIT\n");
        return 2;
    }
    const Version v = version();
    std::printf("test API %s (%u.%u.%u)\n", version_string().c_str(), v.major, v.minor, v.patch);

    Rig rig;
    if (!rig.load_kit(argv[1]))
    {
        std::printf("  FAIL load_kit: %s\n", rig.error().c_str());
        return 1;
    }
    check(rig.cpu_hz() > 0, "the machine's CPU clock: " + std::to_string(rig.cpu_hz()) + " Hz");

    // Power-on to the BIOS's greeting and the monitor's prompt, on the serial line and the screen.
    const std::string GREETING = "BACKPLANE BIOS 0.26";
    check(rig.wait_for(GREETING + "\r\\\r", seconds(2)), "the greeting and the monitor's prompt on the serial line");
    check(rig.wait_for_screen(GREETING, ms(100)), "the greeting on the video card's text (wait_for_screen)");
    const uint64_t frames_before = rig.session().video_frames();
    check(rig.wait_frame(ms(100)) && rig.session().video_frames() >= frames_before + 2,
          "wait_frame: a whole frame shown since");

    // Memory: bytes put in by the API, read by the monitor; a byte the monitor stores, read by the API.
    std::string out;
    const uint32_t at = rig.session().physical(0x0300);
    rig.write_physical(at, {0xA5, 0x5A});
    check(rig.read_physical(at, 2) == std::vector<uint8_t>{0xA5, 0x5A}, "write_physical and read_physical");
    check(answers(rig, "0300.0301\r", "0300: A5 5A", out), "the monitor reads what write_physical put");
    answers(rig, "0310: 42\r", "\\", out);
    check(rig.peek(0x0310) == 0x42 && rig.peek_physical(rig.session().physical(0x0310)) == 0x42,
          "peek and peek_physical read what the monitor stored");

    // The USB keyboard: a line typed there, answered on the serial line.
    rig.take_output();
    check(rig.type_usb("0310\r"), "type_usb");

    check(rig.wait_for("0310: 42", ms(500)), "the monitor answers a line typed on the USB keyboard");
    check(rig.run_until([](const Rig &r) { return r.screen_text().find("0310: 42") != std::string::npos; }, ms(500)),
          "run_until: the answer on the screen too");
    check(!rig.wait_for_screen("never on the screen", ms(5)) &&
              rig.error().find("wait_for_screen") != std::string::npos &&
              rig.error().find("never on the screen") != std::string::npos,
          "a wait that times out says so in error(), naming the wait");
    check(!rig.run_until([](const Rig &) { return false; }, ms(1)) && rig.error().find("run_until") != std::string::npos,
          "run_until's timeout in error()");

    // A break at a label of the kit's bios.rom.lbl: the monitor reading its next line.
    check(rig.label("GETLINE").has_value(), "the kit's labels");
    rig.type("\r");
    check(rig.break_at("GETLINE", ms(100)), "break_at GETLINE");
    check(rig.regs().pc == *rig.label("GETLINE"), "the PC at GETLINE");

    // The SD slot: a blank card in, the card's units read.
    check(rig.insert_sd(std::vector<uint8_t>(1u << 20, 0), "blank"), "insert_sd");
    check(rig.sd() != nullptr && !rig.sd()->unit(1).mounted, "the card's units");

    std::printf("%s\n", failed ? "FAILED" : "all held");
    return failed ? 1 : 0;
}
