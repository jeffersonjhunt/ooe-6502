/**
 * @file test_ooap_regs.cpp
 * @brief The OO-AP's model (ooap.h): its identity, its own registers, its resets, its interrupt and its refusals.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Held to ooap's vendored host contract (ooap/0.7/ooap.h), whose names and numbers it checks the model by.
 */

#include "ooap_vectors.h"

#define OOAP 0 // the registers' names as offsets in the card's block
#include "../../ooap/0.7/ooap.h"

using namespace ooapvec;

namespace
{
    uint8_t status(const Card &c) { return c.peek(OOAP_STATUS); }

    /// A command's one reply's status.
    uint8_t call(Card &c, uint8_t op, const std::vector<uint8_t> &args, std::vector<uint8_t> *data = nullptr)
    {
        CHECK(c.host_command(op, 7, args));
        const auto ev = c.host_events();
        CHECK_EQ(ev.size(), 1u);
        if (ev.size() != 1)
            return 0xFF;
        if (data)
            *data = ev[0].data;
        return ev[0].status;
    }
} // namespace

TEST(the_card_says_what_it_is)
{
    Card c;
    CHECK_EQ(c.peek(OOAP_ID), OOAP_ID_V1);
    CHECK_EQ(c.peek(dp::CLASS), 4);
    CHECK_EQ(c.peek(dp::DEVICE) | c.peek(dp::DEVICE + 1) << 8, OOAP_DEVICE);
    CHECK_EQ(c.peek(dp::MEMSIZE) | c.peek(dp::MEMSIZE + 1) << 8, OOAP_MEMSIZE);
    CHECK_EQ(c.peek(dp::FEATURES), dp::F_FWUPDATE | dp::F_READ | dp::F_WIDE | dp::F_SELFTEST);
    CHECK_EQ(c.peek(dp::FEATURES + 2), OOAP_F_JOBS | OOAP_F_OVERLAYS); // JOB and UCLOAD
    CHECK_EQ(c.peek(dp::FWVER), OOAP_HOST_MAJOR);
    CHECK_EQ(c.peek(dp::FWVER + 1), OOAP_HOST_MINOR);
    CHECK_EQ(c.peek(OOAP_VER) >> 4, 1);
    CHECK_EQ(c.read(0x00), 0xFF);
    CHECK_EQ(c.read(0x10), 0); // PRECMD (host 0.4): 0, none, after a reset
    CHECK_EQ(c.read(0x60), 0xFF);
}

TEST(the_allocation_unit_is_a_slot)
{
    Card c;
    std::vector<uint8_t> size;
    CHECK_EQ(call(c, dp::MEM_ALLOC, {1, 0, 9, 0, 0, 0, 0, 0}, &size), 0);
    CHECK(size == (std::vector<uint8_t>{2 * OOAP_SLOT, 0, 0, 0}));
}

TEST(a_job_of_no_operation_is_refused)
{
    // (UCLOAD's own refusals are test_ooap_overlays', since host 0.3)
    Card c;
    CHECK_EQ(call(c, OOAP_JOB, std::vector<uint8_t>(OOAP_J_LEN, 0)), OOAP_E_BADJOB);
    CHECK_EQ(call(c, OOAP_JOB, std::vector<uint8_t>(OOAP_J_LEN + 4, 0)), dp::E_LENGTH);
}

TEST(the_plans_exchange_at_the_monitor)
{
    // ooap's docs/plan.md, section 10: 2.5 x 1.5 = 3.75, in GW-BASIC's singles; then a divide by 0.
    Card c;
    const auto put = [&c](std::initializer_list<uint8_t> b) {
        uint32_t at = OOAP_OPBUF;
        for (const uint8_t v : b)
            c.write(at++, v);
    };
    c.write(OOAP_FMT, OOAP_FMT_MBF32);
    put({0x00, 0x00, 0x20, 0x82});
    c.write(OOAP_REGSEL, 0x10);
    CHECK_EQ(c.command(OOAP_C_FLD), 0);
    put({0x00, 0x00, 0x40, 0x81});
    CHECK_EQ(c.command(OOAP_C_FMUL), 0);
    c.write(OOAP_REGSEL, 0x01);
    CHECK_EQ(c.command(OOAP_C_FST), 0);
    CHECK_EQ(c.read(OOAP_OPBUF) | c.read(OOAP_OPBUF + 1), 0x00);
    CHECK_EQ(c.read(OOAP_OPBUF + 2), 0x70);
    CHECK_EQ(c.read(OOAP_OPBUF + 3), 0x82);

    c.write(OOAP_REGSEL, 0x12); // R1 / R2, the registers alone; R2 is still 0
    CHECK_EQ(c.command(OOAP_C_FDIV | OOAP_C_REG), OOAP_EC_DZ);
    CHECK_EQ(status(c) & OOAP_ST_ERR, OOAP_ST_ERR);
    CHECK_EQ(c.command(OOAP_C_NOP), 0); // the next CMD clears it
    CHECK_EQ(status(c) & OOAP_ST_ERR, 0);
}

TEST(fmov_fneg_and_fabs_between_registers)
{
    Card c;
    c.write(OOAP_FMT, OOAP_FMT_INT8);
    c.write(OOAP_OPBUF, 5);
    c.write(OOAP_REGSEL, 0x10);
    c.command(OOAP_C_FLD); // R1 = 5
    const auto r3 = [&c] {
        c.write(OOAP_REGSEL, 0x03);
        c.command(OOAP_C_FST);
        return c.peek(OOAP_OPBUF);
    };
    c.write(OOAP_REGSEL, 0x31);
    c.command(OOAP_C_FMOV | OOAP_C_REG);
    CHECK_EQ(r3(), 5);
    c.write(OOAP_REGSEL, 0x31);
    c.command(OOAP_C_FNEG | OOAP_C_REG);
    CHECK_EQ(r3(), 0xFB);
    c.write(OOAP_REGSEL, 0x33);
    c.command(OOAP_C_FABS | OOAP_C_REG);
    CHECK_EQ(r3(), 5);
}

TEST(what_the_card_hasnt_is_refused)
{
    Card c;
    c.write(OOAP_FMT, OOAP_FMT_MBF32);
    CHECK_EQ(c.command(0x3F), OOAP_EC_BADOP);
    CHECK_EQ(c.command(0x80 | OOAP_C_FADD), OOAP_EC_BADOP);
    c.write(OOAP_REGSEL, 0x70); // FATAN2's R[d+1], past R7
    CHECK_EQ(c.command(OOAP_C_FATAN2), OOAP_EC_BADOP);
    c.write(OOAP_REGSEL, 0x60);
    CHECK_EQ(c.command(OOAP_C_FATAN2), OOAP_EC_OPERR); // atan2(0, 0): R6 and OPBUF's 0
    c.write(OOAP_FMT, 8);
    CHECK_EQ(c.command(OOAP_C_FLD), OOAP_EC_BADOP);
    CHECK_EQ(c.command(OOAP_C_FST), OOAP_EC_BADOP);
}

TEST(the_scalar_interrupt_is_own_until_iack)
{
    Card c;
    c.write(dp::ISR, 0xFF); // READY's edge
    c.command(OOAP_C_NOP);
    CHECK_EQ(status(c) & OOAP_ST_IRQ, OOAP_ST_IRQ);
    CHECK(!c.irq()); // IEN is off
    c.write(OOAP_CONTROL, OOAP_CT_RUN | OOAP_CT_IEN);
    CHECK(c.irq());
    CHECK_EQ(c.peek(dp::ISR), dp::IRQ_OWN);
    c.write(OOAP_CONTROL, OOAP_CT_RUN | OOAP_CT_IEN | OOAP_CT_IACK);
    CHECK(!c.irq());
    CHECK_EQ(c.peek(dp::ISR), 0);
    CHECK_EQ(c.peek(OOAP_CONTROL), OOAP_CT_RUN | OOAP_CT_IEN); // the strobe reads 0
}

TEST(a_reset_puts_control_back_and_keeps_vector_memory)
{
    Card c;
    CHECK_EQ(c.peek(OOAP_CONTROL), OOAP_CONTROL_INIT);
    CHECK_EQ(call(c, dp::MEM_ALLOC, {1, 0, 8, 0, 0, 0, 0, 0}), 0);
    CHECK(c.handle_write(1, 0, {0xA5}));
    const auto dirty = [&c] {
        c.write(OOAP_CONTROL, OOAP_CT_RUN | OOAP_CT_IEN | OOAP_CT_ROUND | OOAP_CT_SINGLE);
        c.command(0x3F); // an error, done, interrupting
        CHECK(c.irq());
    };
    const auto clear = [&c] {
        CHECK_EQ(status(c) & (OOAP_ST_BUSY | OOAP_ST_DONE | OOAP_ST_ERR | OOAP_ST_IRQ), 0);
        CHECK_EQ(c.peek(OOAP_ERRCODE), 0);
        CHECK(!c.irq());
    };
    dirty();
    c.bus_reset();
    clear();
    CHECK_EQ(c.peek(OOAP_CONTROL), OOAP_CONTROL_INIT);
    CHECK_EQ(status(c) & OOAP_ST_UCODE, OOAP_ST_UCODE);
    dirty();
    c.write(dp::CTRL, dp::CTRL_RESET);
    clear();
    CHECK_EQ(c.peek(OOAP_CONTROL), OOAP_CONTROL_INIT);
    dirty();
    c.write(OOAP_CONTROL, OOAP_CT_RESET | OOAP_CT_RUN | OOAP_CT_SINGLE); // the scalar unit's: its mode in the store
    clear();
    CHECK_EQ(c.peek(OOAP_CONTROL), OOAP_CT_RUN | OOAP_CT_SINGLE);
    CHECK(c.handle_read(1, 0, 1) == std::vector<uint8_t>{0xA5});

    c.write(OOAP_CMD, OOAP_C_FADD); // one under way is dropped
    c.write(OOAP_CONTROL, OOAP_CT_RESET | OOAP_CT_RUN);
    CHECK(c.next_event() == Device::NO_EVENT); // nothing scheduled: the dropped command never completes
    clear();

    c.write(dp::CTRL, dp::CTRL_FWRESTART); // the firmware down: no microcode until READY
    CHECK_EQ(c.peek(OOAP_CONTROL), OOAP_CONTROL_INIT);
    CHECK_EQ(status(c) & OOAP_ST_UCODE, 0);
    c.write(OOAP_CMD, OOAP_C_NOP);
    CHECK_EQ(c.peek(OOAP_ERRCODE), OOAP_EC_NOUCODE);
    CHECK(c.handle(1) == nullptr);
}

// VER's low nibble is the booted image's .MC revision (ooap.h, VER). The failure it guards: that nibble reading 0, or
// a revision other than the booted image's, at power-on or after a firmware restart, which boots bank 0 again (ooe-6502
// issue 151 item 3's bug; issue 153). It reads the vendored image's own revision byte (the .MC header's byte 8), so an
// ooap pin move needs no change here and no figure is pinned.
TEST(ver_names_the_booted_images_revision)
{
    std::ifstream in(EMU_OOAP_DIR "/ap.mc", std::ios::binary);
    const std::vector<uint8_t> image((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(image.size() > 8);
    if (image.size() <= 8)
        return;
    CHECK(Ooap::firmware_image() == image); // the card boots the vendored image
    const uint8_t revision = image[8];
    CHECK(revision != 0); // else a nibble of 0 (nothing booted) would pass for it

    Card c;
    CHECK_EQ(c.peek(OOAP_VER) >> 4, 1);
    CHECK_EQ(c.peek(OOAP_VER) & 0x0F, revision);

    c.write(dp::CTRL, dp::CTRL_FWRESTART);
    CHECK(up(c));
    CHECK_EQ(status(c) & OOAP_ST_UCODE, OOAP_ST_UCODE);
    CHECK_EQ(c.peek(OOAP_VER) >> 4, 1);
    CHECK_EQ(c.peek(OOAP_VER) & 0x0F, revision);
}

int main() { return ooe::test::run_all(); }
