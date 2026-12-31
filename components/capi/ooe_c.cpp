/**
 * @file ooe_c.cpp
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The C API (ooe_c.h) over a Session: the web page's bindings (apps/web/bindings.cpp), call for call.
 * @version 0.6.0
 * @date 2026-12-31
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Each call is the page's, less embind: a view into the module's memory becomes a pointer good until the next
 * call of its kind, or a copy into the caller's buffer. No exception crosses into C: a call that can fail
 * catches what the core throws and says why in ooe_error(), and the rest are the core's plain accessors. A
 * machine that isn't open answers every call with its "none" (the page's calls need an open machine; a C
 * caller gets a quiet answer instead of a crash).
 */

#include "ooe_c.h"

#include "disasm.h"
#include "disasm65816.h"
#include "session.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <memory>
#include <new>
#include <random>
#include <string>
#include <vector>

using namespace ooe::emu;

#define OOE_STR2(x) #x
#define OOE_STR(x) OOE_STR2(x)

struct ooe_machine
{
    std::unique_ptr<Session> session;
    std::string error;
    uint64_t last_cycles{0};
    std::string output;            ///< ooe_take_output()'s
    std::vector<uint8_t> saved;    ///< ooe_sd_save()'s and ooe_save_disk()'s
    std::string voices;            ///< ooe_sound_device_state()'s
    std::string sid_name, sid_author, sid_released, sid_warnings; ///< ooe_sid_info_state()'s
    bool ooap{false};              ///< ooe_set_ooap()'s, for the next ooe_open()
    bool cpu1{false};              ///< ooe_set_cpu1()'s, for the next ooe_open()
    bool muldiv{true};             ///< ooe_set_muldiv()'s, for the next ooe_open()
};

namespace
{
    /// The open session, or nullptr: every call's guard.
    Session *open(const ooe_machine *m) { return m ? m->session.get() : nullptr; }

    /// A NULL or empty C string as "".
    std::string text(const char *s) { return s ? std::string(s) : std::string(); }

    /// The CPU's view of memory for the disassemblers: peek() and a 65816's peek_long() alone, through the Session
    /// (no bus cycle); a read is a peek and a write goes nowhere, though the disassemblers make neither.
    class PeekBus final : public Bus
    {
    public:
        explicit PeekBus(const Session &s) : s_(s) {}
        uint8_t read(uint16_t addr) override { return s_.peek(addr); }
        void write(uint16_t, uint8_t) override {}
        uint8_t peek(uint16_t addr) const override { return s_.peek(addr); }
        uint8_t read_long(uint32_t addr) override { return s_.peek_long(addr); }
        uint8_t peek_long(uint32_t addr) const override { return s_.peek_long(addr); }

    private:
        const Session &s_;
    };

    /// Run `f`, turning anything the core throws into ooe_error() and `fallback`.
    template <typename F, typename R>
    R guarded(ooe_machine *m, R fallback, F f)
    {
        try
        {
            return f();
        }
        catch (const std::exception &e)
        {
            m->error = e.what();
        }
        catch (...)
        {
            m->error = "unknown error";
        }
        return fallback;
    }
} // namespace

extern "C" {

const char *ooe_version(void)
{
    return OOE_STR(OOE_C_VERSION_MAJOR) "." OOE_STR(OOE_C_VERSION_MINOR) "." OOE_STR(OOE_C_VERSION_PATCH);
}

ooe_machine *ooe_new(void) { return new (std::nothrow) ooe_machine(); }

void ooe_free(ooe_machine *m) { delete m; }

bool ooe_open(ooe_machine *m, const char *machine, const char *rom, const char *symbols)
{
    if (!m)
        return false;
    m->error.clear();
    m->session.reset();
    return guarded(m, false, [&] {
        Session::Config config{text(machine), text(rom), text(symbols)};
        auto device = std::make_shared<std::random_device>();
        config.rng_source = [device] { return static_cast<uint8_t>((*device)()); };
        config.ooap = m->ooap;
        config.cpu1 = m->cpu1;
        config.muldiv = m->muldiv;
        m->session = Session::create(config, m->error);
        return m->session != nullptr;
    });
}

bool ooe_is_open(const ooe_machine *m) { return open(m) != nullptr; }

const char *ooe_error(const ooe_machine *m) { return m ? m->error.c_str() : ""; }

int ooe_run(ooe_machine *m, uint64_t budget)
{
    Session *s = open(m);
    if (!s)
        return OOE_STOP_BUDGET;
    const Session::RunResult r = s->run(budget);
    m->last_cycles = r.cycles;
    return static_cast<int>(r.why);
}

uint64_t ooe_last_cycles(const ooe_machine *m) { return m ? m->last_cycles : 0; }

bool ooe_power_cycle(ooe_machine *m)
{
    Session *s = open(m);
    if (!s)
        return false;
    m->error.clear();
    return guarded(m, false, [&] { return s->power_cycle(m->error); });
}

void ooe_set_ooap(ooe_machine *m, bool on)
{
    if (m)
        m->ooap = on;
}

bool ooe_ooap(const ooe_machine *m) { return m && m->ooap; }

void ooe_set_cpu1(ooe_machine *m, bool on)
{
    if (!m)
        return;
    m->cpu1 = on;
    if (Session *s = open(m))
        s->set_cpu1(on); // at its next power cycle (0.13.0)
}

bool ooe_cpu1(const ooe_machine *m) { return m && m->cpu1; }

void ooe_set_muldiv(ooe_machine *m, bool on)
{
    if (!m)
        return;
    m->muldiv = on;
    if (Session *s = open(m))
        s->set_muldiv(on); // at its next power cycle, as CPU 1's
}

bool ooe_muldiv(const ooe_machine *m) { return m && m->muldiv; }

/* --- the Console card ---------------------------------------------------------------------------------- */

bool ooe_has_card(const ooe_machine *m) { return open(m) && open(m)->has_card(); }

void ooe_set_switches(ooe_machine *m, uint32_t swr)
{
    if (Session *s = open(m))
        s->set_switches(swr);
}

void ooe_set_panel(ooe_machine *m, bool halt, bool bus_cycle)
{
    if (Session *s = open(m))
        s->set_panel(halt, bus_cycle);
}

void ooe_set_lock(ooe_machine *m, bool locked)
{
    if (Session *s = open(m))
        s->set_lock(locked);
}

void ooe_press(ooe_machine *m, unsigned keys)
{
    if (Session *s = open(m))
        s->press(static_cast<uint8_t>(keys));
}

void ooe_start(ooe_machine *m)
{
    if (Session *s = open(m))
        s->start();
}

uint8_t ooe_card_read(const ooe_machine *m, uint8_t offset)
{
    const Session *s = open(m);
    return s ? s->card_read(offset) : 0;
}

void ooe_card_write(ooe_machine *m, uint8_t offset, uint8_t data)
{
    if (Session *s = open(m))
        s->card_write(offset, data);
}

size_t ooe_lights(ooe_machine *m, float *out)
{
    Session *s = open(m);
    if (!s || !out)
        return 0;
    const ConsoleCard::Lights l = s->lights();
    size_t i = 0;
    for (float a : l.addr)
        out[i++] = a;
    for (float d : l.data)
        out[i++] = d;
    out[i++] = l.sync;
    out[i++] = l.rwb;
    out[i++] = l.vpb;
    out[i++] = l.rdy;
    static_assert(ConsoleCard::ADDRESS_LIGHTS + ConsoleCard::DATA_LIGHTS + 4 == OOE_LIGHTS, "ooe_c.h's OOE_LIGHTS");
    return i;
}

size_t ooe_lights816(ooe_machine *m, float *out)
{
    Session *s = open(m);
    if (!s || !out)
        return 0;
    const ConsoleCard::Lights l = s->lights(); // revision 1's A20-A23 and TOPRAM are 0
    size_t i = 0;
    for (float a : l.addr)
        out[i++] = a;
    for (float d : l.data)
        out[i++] = d;
    out[i++] = l.sync;
    out[i++] = l.rwb;
    out[i++] = l.vpb;
    out[i++] = l.rdy;
    for (float a : l.addr_top)
        out[i++] = a;
    out[i++] = l.topram;
    static_assert(OOE_LIGHTS + std::tuple_size<decltype(l.addr_top)>::value + 1 == OOE_LIGHTS_816,
                  "ooe_c.h's OOE_LIGHTS_816");
    return i;
}

void ooe_set_lights(ooe_machine *m, bool on)
{
    if (Session *s = open(m))
        s->set_lights(on);
}

/* --- the serial line ----------------------------------------------------------------------------------- */

void ooe_send(ooe_machine *m, const char *bytes, size_t length)
{
    if (Session *s = open(m); s && bytes)
        s->send(std::string(bytes, length));
}

void ooe_send_break(ooe_machine *m)
{
    if (Session *s = open(m))
        s->send_break();
}

const char *ooe_take_output(ooe_machine *m, size_t *length)
{
    Session *s = open(m);
    if (m)
        m->output = s ? s->take_output() : std::string();
    if (length)
        *length = m ? m->output.size() : 0;
    return m ? m->output.c_str() : "";
}

/* --- the CPU and the bus ------------------------------------------------------------------------------- */

ooe_registers ooe_regs(const ooe_machine *m)
{
    const Session *s = open(m);
    if (!s)
        return ooe_registers{};
    const Registers &r = s->regs();
    return ooe_registers{r.pc, r.a, r.x, r.y, r.s, r.p};
}

uint64_t ooe_cycles(const ooe_machine *m) { return open(m) ? open(m)->cycles() : 0; }
bool ooe_halted(const ooe_machine *m) { return open(m) && open(m)->halted(); }
bool ooe_stopped(const ooe_machine *m) { return open(m) && open(m)->stopped(); }

bool ooe_irq(ooe_machine *m)
{
    Session *s = open(m);
    return s && s->irq();
}

uint8_t ooe_peek(const ooe_machine *m, uint16_t addr) { return open(m) ? open(m)->peek(addr) : 0; }
uint8_t ooe_peek_physical(const ooe_machine *m, uint32_t addr) { return open(m) ? open(m)->peek_physical(addr) : 0; }
uint32_t ooe_physical(const ooe_machine *m, uint16_t addr) { return open(m) ? open(m)->physical(addr) : 0; }

uint8_t ooe_peek_io(const ooe_machine *m, uint16_t offset)
{
    return open(m) ? open(m)->peek_io(static_cast<uint16_t>(offset & 0xFFF)) : 0;
}

int32_t ooe_resolve(const ooe_machine *m, const char *text_in)
{
    const Session *s = open(m);
    uint16_t addr = 0;
    return s && text_in && s->resolve(text_in, addr) ? addr : -1;
}

unsigned ooe_disassemble(const ooe_machine *m, uint16_t addr, char *text_out, size_t size)
{
    const Session *s = open(m);
    if (!s || !text_out || !size)
        return 0;
    if (s->cpu() == "w65c816s")
        return 0; // a 65816's is disasm65816.h's, not here yet
    // The Session's own rule for the 6502's model (session.cpp, build()).
    const Cpu6502::Model model = s->cpu() == "w65c02s" ? Cpu6502::Model::W65C02S : Cpu6502::Model::Nmos6502;
    const PeekBus bus(*s);
    const Disassembly d = disassemble(model, bus, addr, &s->symbols());
    const size_t n = std::min(d.text.size(), size - 1);
    d.text.copy(text_out, n);
    text_out[n] = '\0';
    return d.length;
}

const char *ooe_symbol_at(const ooe_machine *m, uint16_t addr)
{
    const Session *s = open(m);
    const std::string *name = s ? s->symbols().name_at(addr) : nullptr;
    return name ? name->c_str() : nullptr;
}

void ooe_set_trace(ooe_machine *m, bool on, uint32_t depth)
{
    if (Session *s = open(m))
        s->set_trace(on, depth);
}

size_t ooe_trace(const ooe_machine *m, ooe_trace_row *out, size_t max)
{
    const Session *s = open(m);
    if (!s || !out || !max)
        return 0;
    std::vector<Session::TraceRow> rows(max);
    const size_t n = s->trace(rows.data(), rows.size());
    for (size_t i = 0; i < n; ++i)
        out[i] = ooe_trace_row{rows[i].cycle, rows[i].physical, rows[i].cpu, rows[i].data, rows[i].module, rows[i].flags};
    return n;
}

size_t ooe_trace_long(const ooe_machine *m, ooe_trace_row_long *out, size_t max)
{
    const Session *s = open(m);
    if (!s || !out || !max)
        return 0;
    std::vector<Session::TraceRow> rows(max);
    const size_t n = s->trace(rows.data(), rows.size());
    for (size_t i = 0; i < n; ++i)
    {
        const Session::TraceRow &r = rows[i];
        out[i] = ooe_trace_row_long{r.cycle, r.physical, r.cpu, r.bank, r.data, r.module, r.flags};
    }
    return n;
}

const char *ooe_cpu(const ooe_machine *m)
{
    const Session *s = open(m);
    return s ? s->cpu().c_str() : "";
}

ooe_registers816 ooe_regs816(const ooe_machine *m)
{
    static constexpr Registers816 DEFAULTS{};
    const Session *s = open(m);
    const Registers816 &r = s ? s->regs816() : DEFAULTS;
    return ooe_registers816{static_cast<uint32_t>(r.pbr) << 16 | r.pc, r.a, r.x, r.y, r.s, r.d, r.dbr, r.pbr, r.p, r.e};
}

ooe_registers816 ooe_regs816_cpu(const ooe_machine *m, unsigned cpu)
{
    static constexpr Registers816 DEFAULTS{};
    const Session *s = open(m);
    const Registers816 &r = s ? s->regs816(cpu) : DEFAULTS;
    return ooe_registers816{static_cast<uint32_t>(r.pbr) << 16 | r.pc, r.a, r.x, r.y, r.s, r.d, r.dbr, r.pbr, r.p, r.e};
}

bool ooe_cpu1_socket(const ooe_machine *m)
{
    const Session *s = open(m);
    return s && s->cpu1_socket();
}

bool ooe_cpu1_fitted(const ooe_machine *m)
{
    const Session *s = open(m);
    return s && s->cpu1_fitted();
}

bool ooe_cpu1_started(const ooe_machine *m)
{
    const Session *s = open(m);
    return s && s->cpu1_started();
}

int ooe_cpu_state(const ooe_machine *m, unsigned cpu)
{
    const Session *s = open(m);
    if (!s || (cpu == 1 && !s->cpu1_started()))
        return OOE_CPU_HELD;
    return s->stopped(cpu) ? OOE_CPU_STOPPED : s->waiting(cpu) ? OOE_CPU_WAITING : OOE_CPU_RUNNING;
}

uint64_t ooe_cycles_cpu(const ooe_machine *m, unsigned cpu)
{
    const Session *s = open(m);
    return s ? s->cycles(cpu) : 0;
}

int ooe_step_cpu(ooe_machine *m, unsigned cpu)
{
    Session *s = open(m);
    if (!s)
        return OOE_STOP_BUDGET;
    const Session::RunResult r = s->step_cpu(cpu);
    m->last_cycles = r.cycles;
    return static_cast<int>(r.why);
}

uint8_t ooe_peek_long(const ooe_machine *m, uint32_t addr)
{
    const Session *s = open(m);
    return s ? s->peek_long(addr & 0xFFFFFF) : 0;
}

unsigned ooe_disassemble_long(const ooe_machine *m, uint32_t addr, bool m8, bool x8, char *text_out, size_t size)
{
    const Session *s = open(m);
    if (!s || !text_out || !size || s->cpu() != "w65c816s")
        return 0;
    const PeekBus bus(*s);
    const Disassembly d = disassemble65816(bus, addr & 0xFFFFFF, m8, x8, &s->symbols());
    const size_t n = std::min(d.text.size(), size - 1);
    d.text.copy(text_out, n);
    text_out[n] = '\0';
    return d.length;
}

const char *ooe_symbol_at_long(const ooe_machine *m, uint32_t addr)
{
    const Session *s = open(m);
    const std::string *name = s ? s->symbols().name_at_long(addr & 0xFFFFFF) : nullptr;
    return name ? name->c_str() : nullptr;
}

int32_t ooe_resolve_long(const ooe_machine *m, const char *text_in)
{
    const Session *s = open(m);
    uint32_t addr = 0;
    return s && text_in && s->resolve_long(text_in, addr) ? static_cast<int32_t>(addr & 0xFFFFFF) : -1;
}

bool ooe_add_breakpoint(ooe_machine *m, uint32_t addr)
{
    Session *s = open(m);
    return s && s->add_breakpoint(addr);
}

bool ooe_remove_breakpoint(ooe_machine *m, uint32_t addr)
{
    Session *s = open(m);
    return s && s->remove_breakpoint(addr);
}

void ooe_clear_breakpoints(ooe_machine *m)
{
    if (Session *s = open(m))
        s->clear_breakpoints();
}

int ooe_breakpoint_hit(const ooe_machine *m, uint32_t *addr)
{
    const Session *s = open(m);
    unsigned cpu = 0;
    uint32_t pc = 0;
    if (!s || !s->breakpoint_hit(cpu, pc))
        return -1;
    if (addr)
        *addr = pc;
    return static_cast<int>(cpu);
}

/* --- the clock ----------------------------------------------------------------------------------------- */

void ooe_set_clock(ooe_machine *m, uint32_t hz)
{
    if (Session *s = open(m))
        s->set_cpu_rate(hz);
}

uint32_t ooe_native_hz(const ooe_machine *m) { return open(m) ? open(m)->own_cpu_hz() : 0; }
uint32_t ooe_fixed_hz(const ooe_machine *m) { return open(m) ? open(m)->fixed_hz() : 0; }

size_t ooe_speeds(const ooe_machine *m, uint32_t *out, size_t max)
{
    const Session *s = open(m);
    if (!s)
        return 0;
    static_assert(Machine::SPEED_NATIVE == OOE_SPEED_NATIVE && Machine::SPEED_MAX == OOE_SPEED_MAX, "ooe_c.h's speeds");
    const std::vector<uint32_t> speeds = s->speeds();
    for (size_t i = 0; i < speeds.size() && i < max && out; ++i)
        out[i] = speeds[i];
    return speeds.size();
}

/* --- the video card ------------------------------------------------------------------------------------ */

// The screen is either card's: the OO-1's video card or the OO-2's (Session::video_frame()).
bool ooe_has_video(const ooe_machine *m) { return open(m) && open(m)->has_video(); }

uint64_t ooe_video_frames(const ooe_machine *m) { return open(m) ? open(m)->video_frames() : 0; }

const uint8_t *ooe_video_frame(const ooe_machine *m)
{
    static_assert(VideoCard::WIDTH == OOE_VIDEO_WIDTH && VideoCard::HEIGHT == OOE_VIDEO_HEIGHT, "ooe_c.h's frame");
    static_assert(DpVideo::WIDTH == OOE_VIDEO_WIDTH && DpVideo::HEIGHT == OOE_VIDEO_HEIGHT, "ooe_c.h's frame");
    const uint32_t *f = open(m) ? open(m)->video_frame() : nullptr;
    return f ? reinterpret_cast<const uint8_t *>(f) : nullptr;
}

unsigned ooe_video_width(const ooe_machine *m) { return open(m) ? open(m)->video_width() : 0; }

unsigned ooe_video_height(const ooe_machine *m) { return open(m) ? open(m)->video_height() : 0; }

uint32_t ooe_vram_size(const ooe_machine *m) { return ooe_has_video(m) ? VideoCard::MEMORY_SIZE : 0; }

uint8_t ooe_vram_peek(const ooe_machine *m, uint32_t addr)
{
    const VideoCard *v = open(m) ? open(m)->video() : nullptr;
    return v ? v->card_peek(addr & 0xFFFFFF) : 0xFF;
}

void ooe_vram_poke(ooe_machine *m, uint32_t addr, uint8_t data)
{
    if (VideoCard *v = open(m) ? open(m)->video() : nullptr)
        v->card_poke(addr & 0xFFFFFF, data);
}

/* --- the USB card -------------------------------------------------------------------------------------- */

namespace
{
    UsbCard *usb(const ooe_machine *m) { return open(m) ? open(m)->usb() : nullptr; }
} // namespace

bool ooe_has_usb(const ooe_machine *m) { return usb(m) != nullptr; }

void ooe_usb_key(ooe_machine *m, uint8_t usage, bool down)
{
    if (UsbCard *u = usb(m))
        u->queue_key(usage, down); // at the keyboard's pace
}

uint32_t ooe_usb_queued(const ooe_machine *m)
{
    const UsbCard *u = usb(m);
    return u ? static_cast<uint32_t>(u->queued()) : 0;
}

void ooe_usb_drop_keys(ooe_machine *m)
{
    if (UsbCard *u = usb(m))
        u->drop_queue();
}

void ooe_usb_mouse_to(ooe_machine *m, int32_t x, int32_t y)
{
    if (UsbCard *u = usb(m))
        u->mouse_to(x, y);
}

void ooe_usb_mouse_move(ooe_machine *m, int32_t dx, int32_t dy)
{
    if (UsbCard *u = usb(m))
        u->mouse_move(dx, dy);
}

void ooe_usb_mouse_buttons(ooe_machine *m, uint8_t buttons)
{
    if (UsbCard *u = usb(m))
        u->mouse_buttons(buttons);
}

void ooe_usb_mouse_wheel(ooe_machine *m, int32_t steps)
{
    if (UsbCard *u = usb(m))
        u->mouse_wheel(steps);
}

int ooe_usb_leds(const ooe_machine *m)
{
    static_assert(UsbCard::LED_NUM == OOE_USB_LED_NUM && UsbCard::LED_CAPS == OOE_USB_LED_CAPS &&
                      UsbCard::LED_SCROLL == OOE_USB_LED_SCROLL,
                  "ooe_c.h's OOE_USB_LED_*");
    const UsbCard *u = usb(m);
    return u ? u->leds() : -1;
}

bool ooe_usb_caps_lock(const ooe_machine *m)
{
    const UsbCard *u = usb(m);
    return u != nullptr && u->caps_lock();
}

bool ooe_usb_mouse_mode(const ooe_machine *m, bool *absolute, uint16_t *max_x, uint16_t *max_y)
{
    // The card's own registers, by its offsets: where the machine maps the card doesn't matter.
    const UsbCard *u = usb(m);
    const auto word = [u](uint8_t reg) { return static_cast<uint16_t>(u->peek(reg) | u->peek(reg + 1u) << 8); };
    if (absolute)
        *absolute = u && (u->peek(UsbCard::MCTRL) & UsbCard::ABSOLUTE) != 0;
    if (max_x)
        *max_x = u ? word(UsbCard::MAXX) : 0;
    if (max_y)
        *max_y = u ? word(UsbCard::MAXY) : 0;
    return u != nullptr;
}

/* --- the joysticks ------------------------------------------------------------------------------------- */

bool ooe_has_joysticks(const ooe_machine *m) { return open(m) && open(m)->joysticks() != nullptr; }

void ooe_set_joystick(ooe_machine *m, unsigned n, uint8_t bits)
{
    if (Session *s = open(m))
        s->set_joystick(n, bits);
}

uint8_t ooe_joystick(const ooe_machine *m, unsigned n)
{
    const JoystickPorts *j = open(m) ? open(m)->joysticks() : nullptr;
    return j ? j->pressed(n) : 0;
}

bool ooe_has_pads(const ooe_machine *m) { return open(m) && open(m)->has_pads(); }

void ooe_set_pad(ooe_machine *m, unsigned n, uint16_t bits)
{
    if (Session *s = open(m))
        s->set_pad(n, bits);
}

void ooe_unplug_pad(ooe_machine *m, unsigned n)
{
    if (Session *s = open(m))
        s->unplug_pad(n);
}

uint16_t ooe_pad(const ooe_machine *m, unsigned n) { return open(m) ? open(m)->pad(n) : uint16_t{0}; }

/* --- the SD card --------------------------------------------------------------------------------------- */

bool ooe_has_sd(const ooe_machine *m) { return open(m) && open(m)->sd() != nullptr; }

bool ooe_insert_sd(ooe_machine *m, const uint8_t *bytes, size_t length, const char *name)
{
    Session *s = open(m);
    if (!s)
        return false;
    m->error.clear();
    return guarded(m, false, [&] {
        if (length >= SdMedia::SECTOR)
            s->eject_sd(); // the old card's memory back first: two big ones needn't be held at once
        std::vector<uint8_t> image(bytes, bytes + (bytes ? length : 0));
        return s->insert_sd(std::move(image), text(name), m->error);
    });
}

void ooe_eject_sd(ooe_machine *m)
{
    if (Session *s = open(m))
        s->eject_sd();
}

int ooe_sd_info(const ooe_machine *m)
{
    const MemoryMedia *i = open(m) ? open(m)->sd_image() : nullptr;
    return i ? (i->dirty() ? 1 : 0) | (i->write_protected() ? 2 : 0) : -1;
}

uint64_t ooe_sd_sectors(const ooe_machine *m)
{
    const SdMedia *media = open(m) ? open(m)->sd_media() : nullptr;
    return media ? media->sectors() : 0;
}

const uint8_t *ooe_sd_save(ooe_machine *m, size_t *length)
{
    MemoryMedia *i = open(m) ? open(m)->sd_image() : nullptr;
    if (length)
        *length = 0;
    if (!i)
        return nullptr;
    m->saved = i->bytes(); // a copy: the card's bytes stay the machine's
    i->clean();
    if (length)
        *length = m->saved.size();
    return m->saved.data();
}

void ooe_set_sd_write_protect(ooe_machine *m, bool on)
{
    if (SdMedia *media = open(m) ? open(m)->sd_media() : nullptr)
        media->set_write_protected(on);
}

int ooe_sd_status(const ooe_machine *m)
{
    SdCard *c = open(m) ? open(m)->sd() : nullptr;
    return c ? c->peek(SdCard::STATUS) : -1;
}

uint64_t ooe_sd_commands(const ooe_machine *m)
{
    SdCard *c = open(m) ? open(m)->sd() : nullptr;
    return c ? c->commands() : 0;
}

/* --- the sound card ------------------------------------------------------------------------------------ */

void ooe_set_audio_rate(ooe_machine *m, uint32_t rate)
{
    if (Session *s = open(m))
        s->set_audio_rate(rate);
}

size_t ooe_take_audio(ooe_machine *m, float *out, size_t max_frames)
{
    Session *s = open(m);
    return s && out ? s->take_audio(out, max_frames) : 0;
}

ooe_sound_cpu ooe_sound_cpu_state(const ooe_machine *m)
{
    const SoundCard *c = open(m) ? open(m)->sound_chips() : nullptr;
    if (!c)
        return ooe_sound_cpu{};
    const Registers &r = c->cpu().regs();
    ooe_sound_cpu out{};
    out.has = true;
    out.pc = r.pc, out.a = r.a, out.x = r.x, out.y = r.y, out.s = r.s, out.p = r.p;
    out.state = static_cast<uint8_t>(c->cpu().state());
    out.cycles = c->cpu().cycles();
    out.ddr = static_cast<uint8_t>(c->port_ddr());
    out.port = static_cast<uint8_t>(c->port_data());
    out.timer = static_cast<uint16_t>(c->timer());
    out.latch = static_cast<uint16_t>(c->timer_latch());
    out.timer_on = c->timer_running();
    out.frame = static_cast<uint8_t>(c->frame_flags());
    out.frame_en = static_cast<uint8_t>((c->frame_enabled() ? SoundCard::FRAMEEN_IRQ : 0u) |
                                        (c->raster_shown() ? SoundCard::FRAMEEN_RASTER : 0u));
    out.raster = static_cast<uint16_t>(c->raster_line());
    return out;
}

int ooe_sound_voice(const ooe_machine *m, unsigned chip, unsigned voice)
{
    const SoundCard *c = open(m) ? open(m)->sound_chips() : nullptr;
    if (!c)
        return -1;
    const Sid::Voice &v = c->chip(chip).voice(voice);
    return v.envelope | static_cast<int>(v.phase) << 8 | (v.frozen ? 1 << 10 : 0);
}

ooe_sound_device ooe_sound_device_state(ooe_machine *m)
{
    const SoundEngine *d = open(m) ? open(m)->sound_engine() : nullptr;
    if (!d)
        return ooe_sound_device{};
    const SoundFw &f = d->firmware();
    m->voices.clear();
    for (unsigned v = 0; v < SoundFw::VOICES; ++v)
        m->voices += f.voice_use(v) == SoundFw::V_EFFECT ? 'E' : f.voice_use(v) == SoundFw::V_MUSIC ? 'M' : '.';
    ooe_sound_device out{};
    out.has = true;
    out.tune = static_cast<uint8_t>(f.tune_state());
    out.music = static_cast<uint8_t>(f.music_state());
    out.stream0 = static_cast<uint8_t>(f.stream_state(0));
    out.stream1 = static_cast<uint8_t>(f.stream_state(1));
    out.store_free = static_cast<uint32_t>(f.store_free());
    out.store = static_cast<uint32_t>(f.store_bytes());
    out.boot = f.boot_sound_playing();
    out.beep = f.beeping();
    out.voices = m->voices.c_str();
    out.notes = static_cast<uint32_t>(f.notes_waiting());
    out.image = static_cast<uint32_t>(f.running_slot());
    return out;
}

size_t ooe_sound_sids(const ooe_machine *m, uint8_t *out)
{
    const SoundCard *c = open(m) ? open(m)->sound_chips() : nullptr;
    if (!c || !out)
        return 0;
    for (unsigned chip = 0; chip < 2; ++chip)
        for (unsigned r = 0; r < 25; ++r)
            out[25 * chip + r] = c->sid(chip)[r];
    return OOE_SID_REGS;
}

bool ooe_sound_running(const ooe_machine *m) { return open(m) && open(m)->tune_playing(); }

bool ooe_load_sid(ooe_machine *m, const uint8_t *bytes, size_t length, unsigned song)
{
    Session *s = open(m);
    if (!s)
        return false;
    m->error.clear();
    return guarded(m, false, [&] {
        const std::vector<uint8_t> data(bytes, bytes + (bytes ? length : 0));
        return s->play_sid(data, song, m->error);
    });
}

bool ooe_sid_song(ooe_machine *m, unsigned song)
{
    Session *s = open(m);
    if (!s)
        return false;
    m->error.clear();
    return guarded(m, false, [&] { return s->play_song(song, m->error); });
}

void ooe_stop_sid(ooe_machine *m)
{
    if (Session *s = open(m))
        s->stop_sid();
}

ooe_sid_info ooe_sid_info_state(ooe_machine *m)
{
    const Session *s = open(m);
    const SidFile *f = s ? s->sid() : nullptr;
    if (!f)
        return ooe_sid_info{};
    m->sid_name = f->name;
    m->sid_author = f->author;
    m->sid_released = f->released;
    m->sid_warnings.clear();
    for (const auto &w : s->sid_warnings())
        m->sid_warnings += (m->sid_warnings.empty() ? "" : "\n") + w;
    ooe_sid_info out{};
    out.has = true;
    out.name = m->sid_name.c_str();
    out.author = m->sid_author.c_str();
    out.released = m->sid_released.c_str();
    out.warnings = m->sid_warnings.c_str();
    out.songs = f->songs;
    out.song = s->sid_song();
    out.rsid = f->rsid;
    out.ntsc = f->ntsc();
    out.mos8580 = f->model() == SidModel::Mos8580;
    return out;
}

/* --- the real-time clock and the north bridge ---------------------------------------------------------- */

void ooe_set_rtc(ooe_machine *m, double ms)
{
    Session *s = open(m);
    if (!s)
        return;
    const double seconds = std::floor(ms / 1000);
    s->set_rtc_time(Ds3231::from_seconds(static_cast<int64_t>(seconds)), static_cast<unsigned>(ms - seconds * 1000));
}

void ooe_sync_rtc(ooe_machine *m, double ms)
{
    if (Session *s = open(m))
        s->sync_rtc(static_cast<int64_t>(std::floor(ms)));
}

size_t ooe_rtc(const ooe_machine *m, uint8_t *out)
{
    const BackplaneBridge *b = open(m) ? open(m)->bridge() : nullptr;
    if (!b || !out)
        return 0;
    constexpr size_t chip = 16;
    static_assert(chip + Ds3231::REGISTERS == OOE_RTC_BYTES, "ooe_c.h's OOE_RTC_BYTES");
    for (size_t i = 0; i < OOE_RTC_BYTES; ++i)
        out[i] = 0;
    for (unsigned i = 0; i < BackplaneBridge::TIME_REGS; ++i)
        out[i] = b->rtc_time()[i];
    out[7] = b->rtcctl();
    out[8] = b->peek(BackplaneBridge::RTCREG);
    out[9] = b->peek(BackplaneBridge::RTCDATA);
    out[10] = b->set_pending();
    for (uint8_t r = 0; r < Ds3231::REGISTERS; ++r)
        out[chip + r] = b->rtc()->read(r);
    return OOE_RTC_BYTES;
}

size_t ooe_timebase(const ooe_machine *m, uint8_t *out)
{
    const BackplaneBridge *b = open(m) ? open(m)->bridge() : nullptr;
    if (!b || !out)
        return 0;
    out[0] = b->tbctl();
    for (unsigned i = 0; i < 4; ++i)
        out[1 + i] = static_cast<uint8_t>(b->ms() >> 8 * i);
    out[5] = static_cast<uint8_t>(b->mss());
    out[6] = static_cast<uint8_t>(b->mss() >> 8);
    return OOE_TIMEBASE_BYTES;
}

size_t ooe_random(const ooe_machine *m, uint8_t *out)
{
    const BackplaneBridge *b = open(m) ? open(m)->bridge() : nullptr;
    if (!b || !out)
        return 0;
    out[0] = b->rngst();
    out[1] = static_cast<uint8_t>(b->pool_size());
    return OOE_RANDOM_BYTES;
}

/* --- Apple II mode ------------------------------------------------------------------------------------- */

bool ooe_load_cartridge(ooe_machine *m, const char *rom, const char *chars, const char *boot, const char *sequencer)
{
    Session *s = open(m);
    if (!s)
        return false;
    m->error.clear();
    return guarded(m, false, [&] {
        std::vector<std::string> parts;
        if (!text(rom).empty())
            parts.push_back(text(rom));
        return s->set_cartridge(parts, text(chars), text(boot), text(sequencer), m->error);
    });
}

bool ooe_apple_mode(const ooe_machine *m) { return open(m) && open(m)->apple_mode(); }

int32_t ooe_apple_switches(const ooe_machine *m)
{
    const AppleSwitches *s = open(m) ? open(m)->apple_switches() : nullptr;
    if (!s)
        return -1;
    const auto bit = [](bool on, unsigned b) { return on ? b : 0u; };
    const unsigned v = bit(s->text, OOE_APPLE_TEXT) | bit(s->mixed, OOE_APPLE_MIXED) | bit(s->page2, OOE_APPLE_PAGE2) |
                       bit(s->hires, OOE_APPLE_HIRES) | bit(s->col80, OOE_APPLE_COL80) |
                       bit(s->store80, OOE_APPLE_STORE80) | bit(s->altchar, OOE_APPLE_ALTCHAR) |
                       bit(s->dhires, OOE_APPLE_DHIRES) | bit(s->ramrd, OOE_APPLE_RAMRD) |
                       bit(s->ramwrt, OOE_APPLE_RAMWRT) | bit(s->altzp, OOE_APPLE_ALTZP) |
                       bit(s->intcxrom, OOE_APPLE_INTCXROM) | bit(s->slotc3rom, OOE_APPLE_SLOTC3ROM) |
                       bit(s->intc8rom, OOE_APPLE_INTC8ROM) | bit(s->lc_bank2, OOE_APPLE_LC_BANK2) |
                       bit(s->lc_read, OOE_APPLE_LC_READ) | bit(s->lc_write, OOE_APPLE_LC_WRITE) |
                       bit(s->ioudis, OOE_APPLE_IOUDIS) | unsigned{s->an & 0x0Fu} << OOE_APPLE_AN_SHIFT;
    return static_cast<int32_t>(v);
}

/* --- the Disk II --------------------------------------------------------------------------------------- */

bool ooe_insert_disk(ooe_machine *m, unsigned drive, const uint8_t *bytes, size_t length, const char *name)
{
    Session *s = open(m);
    if (!s)
        return false;
    m->error.clear();
    return guarded(m, false, [&] {
        return s->insert_disk(drive, std::vector<uint8_t>(bytes, bytes + (bytes ? length : 0)), text(name), m->error);
    });
}

void ooe_eject_disk(ooe_machine *m, unsigned drive)
{
    if (Session *s = open(m))
        s->eject_disk(drive);
}

int ooe_disk_info(const ooe_machine *m, unsigned drive)
{
    const DiskImage *d = open(m) ? open(m)->disk(drive) : nullptr;
    if (!d)
        return -1;
    return (d->changed() ? 1 : 0) | (d->write_protected() ? 2 : 0) | static_cast<int>(d->format()) << 4;
}

uint64_t ooe_disk_writes(const ooe_machine *m, unsigned drive)
{
    const DiskImage *d = open(m) ? open(m)->disk(drive) : nullptr;
    return d ? d->writes() : 0;
}

const uint8_t *ooe_save_disk(ooe_machine *m, unsigned drive, const char *format, size_t *length)
{
    if (length)
        *length = 0;
    Session *s = open(m);
    if (!s)
        return nullptr;
    m->error.clear();
    const DiskImage *d = s->disk(drive);
    if (!d)
    {
        m->error = "no disk in drive " + std::to_string(drive + 1);
        return nullptr;
    }
    const std::string f = text(format);
    const bool ok = guarded(m, false, [&] {
        if (f == "woz")
        {
            m->saved = d->to_woz();
            return true;
        }
        return d->to_sectors(f == "po" ? DiskImage::Format::Prodos : DiskImage::Format::Dos, m->saved, m->error);
    });
    if (!ok)
        return nullptr;
    if (length)
        *length = m->saved.size();
    return m->saved.data();
}

void ooe_set_write_protect(ooe_machine *m, unsigned drive, bool on)
{
    if (DiskImage *d = open(m) ? open(m)->disk(drive) : nullptr)
        d->set_write_protected(on);
}

int32_t ooe_disk_status(const ooe_machine *m)
{
    Disk2Card *c = open(m) ? open(m)->disk2() : nullptr;
    if (!c)
        return -1;
    const Disk2Card::Status st = c->status();
    return (st.motor ? 1 : 0) | (st.spinning ? 2 : 0) | (st.drive ? 4 : 0) | (st.q6 ? 8 : 0) | (st.q7 ? 16 : 0) |
           st.data << 8 | (st.phases & 0xF) << 16;
}

unsigned ooe_disk_quarter(const ooe_machine *m, unsigned drive)
{
    Disk2Card *c = open(m) ? open(m)->disk2() : nullptr;
    return c ? c->status().quarter_track[drive % Disk2Card::DRIVES] : 0;
}

} // extern "C"
