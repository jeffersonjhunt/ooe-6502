#pragma once

/**
 * @file sound_fw.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The sound card's firmware, revision 3: the card as a device (hw/design.md, "Sound card revision 3").
 * @version 0.1.0
 * @date 2026-11-23
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Portable C++ with no emulator dependency (the spec's Q2): it is the card's
 * code on a part that runs C++, or the reference model an FPGA is tested
 * against. It talks to the chips only through SoundFwPort, which the
 * emulator's front end (sound_card3.h) implements over its 6510, SIDs and
 * ES5503, and a test implements as a fake.
 *
 * Time is the card's own: a count of 48 kHz samples (the digital path's
 * rate), advanced by advance(). A millisecond is 48 samples, so the
 * firmware's millisecond steps fall on exact sample counts. A command record
 * runs at the first sample at least LATENCY_US after its last byte came (the
 * byte's card time: the sample now and its fraction, which a front end
 * gives cmd_write()), once the commands before it have run and the event
 * FIFO has room for its reply; XFERABORT alone runs at once, even behind a
 * record waiting for the transfer it ends. The start-up after power-on or
 * FWRESTART takes STARTUP_MS. Both have test hooks. Results
 * depend on the samples advanced and the bytes given at each, never on how
 * the caller splits its calls.
 *
 * The host's side is the card's registers' (the front end maps them): the
 * command FIFO (CMD, CMDFREE), the event FIFO (EVT, EVTLEN), DATA for the
 * open transfer (XLEFT, XTAG), ERROR and the status bits. The records,
 * commands, events and their layouts are the spec's, with the interface
 * details of its S1 appendix.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "emu_build_config.h" // EMU_FAULT_HOOKS, by the variant (cmake/variants.cmake)
#include "crc32.h"
#include "sid_plan.h"
#include "sound_dsp.h"
#include "sound_mod.h"

namespace ooe::emu
{
    // Crc32 (CHECKSUM's and the firmware image's) is crc32.h's, shared with the device protocol's base.

    /// The boot sound as an object (tools/mkbootsound.py's layout, version 1): a 16-byte header ("OOBS", the
    /// version, the header's length, the sequence's and the samples' lengths, a CRC-32 of what follows), the
    /// sequence the player steps through (docsnd.s's, as revision 2's 6510 played it) and the samples, wave RAM's
    /// image from 0. The OO-1's card (revision 3) keeps it in its own flash; on the OO-2 the ROM loads it under a
    /// handle (BOOT_LOAD) from its flash's pages 9-10 (oo-2's hw/design.md, "The splash's sound").
    struct BootSeq
    {
        static constexpr uint32_t HEADER = 16, SEQ_FIXED = 28;
        static constexpr uint8_t VERSION = 1;
        static constexpr unsigned VOICES = 6, OSCS = 24;        ///< the player's: its voices on 24 oscillators
        static constexpr uint32_t WAVE_MOST = 0x14000;          ///< the ES5503's lower 80 KB, the boot sound's
        static constexpr uint8_t RIGHT = 1, BODY = 2, WIND = 4, MAIN = 8; ///< a voice's flags
        uint16_t frames{0};
        uint8_t len{0}, impact{0}, whoosh{0}, shift{0};
        uint16_t f_crack{0}, f_push{0}, f_thunk{0};
        uint8_t crack_vl{0}, crack_vr{0};
        uint8_t t_engine{0}, t_wind{0}, t_crack{0}, t_push{0}, t_thunk_l{0}, t_thunk_r{0};
        uint8_t p_engine{0}, p_wind{0}, p_crack{0}, p_push{0}, p_thunk_l{0}, p_thunk_r{0};
        std::array<uint8_t, VOICES> t0{}, i0{}, fl{}, dlo{}, dhi{};
        std::array<uint8_t, 255> pitch_lo{}, pitch_hi{}, vol_l{}, vol_r{};
        uint32_t wave_at{0}, wave_len{0}; ///< the samples' offset in the object, and their length
        /// `n` bytes at `p` as an object: false if they aren't one (the class's E_DATA). `crc`: its CRC-32 checked.
        static bool parse(const uint8_t *p, size_t n, BootSeq &out, bool crc = true);
    };

    /// What the firmware needs of the chips. The emulator's front end implements it over its parts; a real
    /// card's would be pins or an FPGA's cores. Every call is at the firmware's current sample.
    class SoundFwPort
    {
    public:
        virtual ~SoundFwPort() = default;
        /// Every chip quiet: the 6510 stopped, both SIDs' registers 0, the ES5503's oscillators halted.
        virtual void silence() = 0;

        // The 6510 and the tune's SIDs.
        /// Reset the chips (the 6510, CIA 1 and both SIDs as at power-on), set their model, put the plan's blocks
        /// into the 6510's RAM and reset it running, on the NTSC clock or PAL's, its second SID at $D500 or $D420 (today's decode).
        virtual void tune_start(const SidPlan &plan, bool ntsc, bool sid_b_d500) = 0;
        /// Stop the 6510 and silence both SIDs.
        virtual void tune_stop() = 0;
        /// Hold the 6510 where it is, each SID's volume nibble 0 (true); or put them back and run on (false).
        virtual void tune_hold(bool held) = 0;
        /// The 6510 met a JAM opcode: true, and its address.
        virtual bool tune_jammed(uint16_t &pc) = 0;
        /// The play calls since tune_start(): the stub's writes to $DE00.
        virtual uint64_t play_calls() = 0;
        /// The 6510's cycles from the last frame's interrupt to its play call's end.
        virtual uint32_t play_cycles() = 0;
        /// SID `chip`'s 25 registers as last written, by the 6510 or the firmware.
        virtual void sid_regs(unsigned chip, uint8_t out[25]) = 0;
        /// A SID register written by the firmware (its own voices: effects, music).
        virtual void sid_write(unsigned chip, unsigned reg, uint8_t data) = 0;

        // The ADC: the SIDs' sound.
        /// The ADC's rate (48,000 on the card; 0: the SIDs aren't heard, as a front end may save their cost).
        virtual uint32_t adc_hz() = 0;
        /// The ADC's samples since the last call, appended: SID A's then SID B's, each chip's own output.
        virtual void adc_take(std::vector<float> &out) = 0;

        // The ES5503.
        virtual void doc_write(uint8_t reg, uint8_t data) = 0;
        virtual uint8_t doc_read(uint8_t reg) = 0;
        /// Wave RAM from `addr`.
        virtual void doc_ram(uint32_t addr, const uint8_t *bytes, size_t n) = 0;
        /// One frame of the digital path's (1/48,000 s): the chip stepped at its own rate, its output then,
        /// left and right (signed 16-bit).
        /// The ES5503's output frame, by source: out[0] and out[1] the effects' and the boot sound's (left and right:
        /// every channel but 2 and 3, by its evenness), out[2] and out[3] music's (channels 2 and 3).
        virtual void doc_frame(int16_t out[4]) = 0;
        /// Oscillator `osc`'s accumulator (24 bits), where its table is being read: the long samples' feed
        /// (firmware 1.1's LONG) refills the table behind it. An emulator stand-in: the real ES5503 has no register
        /// that reads an oscillator's position, but the card's firmware can work it out exactly from the frequency it
        /// set and the time since the start (or by counting the table's wrap interrupts). A front end with no long
        /// samples answers 0.
        virtual uint32_t doc_accumulator(unsigned osc)
        {
            (void)osc;
            return 0;
        }
    };

    /// The OO-2's front end, the device protocol's base (dp_sound.h), as the firmware's dialect for it needs it: the
    /// card's memory and its handles, the transfer a load opens, and the protocol's event records. A handle is
    /// the host's (1-65,535); the base keeps the allocator, the firmware which handles are its typed objects.
    class SoundFwHost
    {
    public:
        virtual ~SoundFwHost() = default;
        /// A class event (kind $20-$EF): its tag, status and payload, stamped and masked by the base.
        virtual void dp_post(uint8_t kind, uint8_t tag, uint8_t status, const std::vector<uint8_t> &payload) = 0;
        /// A new handle `h` of `len` bytes of card memory. @return 0 and `addr`, E_HANDLE (in use) or E_MEMORY
        virtual uint8_t dp_alloc(uint16_t h, uint32_t len, uint32_t &addr) = 0;
        /// Handle `h` freed (its object already let go by the firmware).
        virtual void dp_release(uint16_t h) = 0;
        /// Handle `h` exists, of any kind (a plain MEM_ALLOC handle too).
        virtual bool dp_exists(uint16_t h) const = 0;
        /// The command running opens a transfer from the host into card memory: `spans` (address, length), in
        /// order, naming handle `h` (0: none).
        virtual void dp_receive(uint16_t h, const std::vector<std::pair<uint32_t, uint32_t>> &spans) = 0;
        /// Card memory free, in bytes (MEM_INFO's).
        virtual uint32_t dp_free_bytes() const = 0;
    };

    class SoundFw
    {
    public:
        // --- the card's constants ------------------------------------------------------------------------
        static constexpr uint32_t RATE = 48'000;                ///< the digital path, and the firmware's clock
        static constexpr uint32_t SAMPLES_PER_MS = RATE / 1000; ///< 48
        static constexpr uint32_t LATENCY_US = 20;              ///< a command runs this long after its last byte
        static constexpr uint32_t STARTUP_MS = 20;              ///< power-on or FWRESTART to READY
        static constexpr uint32_t TONE_TOP_HZ = 20'000;         ///< the tone generator's top: BEEP's, and music's (a rest above)
        static constexpr size_t CMD_BYTES = 1024, EVT_BYTES = 2048;
        static constexpr size_t RECORD_MAX = 256;               ///< a command record: 3 + n, n at most 253
        static constexpr uint8_t CARD_TYPE = 0xA3;
        static constexpr uint8_t VERSION_MAJOR = 1, VERSION_MINOR = 1;
        static constexpr uint16_t BUILD = 1;
        static constexpr unsigned TUNE_SLOTS = 4, SAMPLE_SLOTS = 256, EFFECTS = 256, MUSIC_SLOTS = 32, STREAMS = 2;

        enum Command : uint8_t
        {
            NOP = 0x00,
            IDENTIFY = 0x01,
            STOPALL = 0x02,
            FREEALL = 0x03,
            EVENTS = 0x04,
            LOSTCLR = 0x05,
            TIME = 0x06,
            SELFTEST = 0x07,
            CHECKSUM = 0x08,
            BOOTSOUND = 0x09,
            FW_BEGIN = 0x0D,
            FW_COMMIT = 0x0E,
            XFERABORT = 0x0F,
            TUNE_LOAD = 0x20,
            TUNE_PLAY = 0x21,
            TUNE_STOP = 0x22,
            TUNE_PAUSE = 0x23,
            TUNE_RESUME = 0x24,
            TUNE_STATUS = 0x25,
            TUNE_INFO = 0x26,
            TUNE_FREE = 0x27,
            SAMPLE_LOAD = 0x30,
            EFFECT_DEF = 0x31,
            EFFECT_LOAD = 0x32,
            PLAY = 0x33,
            VOICE_STOP = 0x34,
            BANK_FREE = 0x35,
            MUSIC_LOAD = 0x40,
            MUSIC_PLAY = 0x41,
            MUSIC_STOP = 0x42,
            MUSIC_PAUSE = 0x43,
            MUSIC_RESUME = 0x44,
            MUSIC_STATUS = 0x45,
            MUSIC_THRESH = 0x46,
            STREAM_OPEN = 0x50,
            STREAM_DATA = 0x51,
            STREAM_END = 0x52,
            STREAM_NEXT = 0x53,
            STREAM_PAUSE = 0x54,
            STREAM_RESUME = 0x55,
            STREAM_FLUSH = 0x56,
            STREAM_STATUS = 0x57,
            STREAM_CLOSE = 0x58,
            BEEP = 0x60,
            BELL = 0x61,
            VOLUME = 0x70,
            MIX = 0x71,
            EQ = 0x72,
            EQ_ALL = 0x73,
            EQ_ON = 0x74,
            VIS = 0x75,
            SIDREGS = 0x76,
            LEVELS = 0x77,
        };
        enum Kind : uint8_t
        {
            EV_NONE = 0x00,
            EV_REPLY = 0x01,
            EV_XFERDONE = 0x10,
            EV_FWRESULT = 0x11,
            EV_TUNE_STARTED = 0x20,
            EV_TUNE_STALL = 0x21,
            EV_TUNE_JAM = 0x22,
            EV_TUNE_ENDED = 0x23,
            EV_VOICE_DONE = 0x30,
            EV_VOICE_STOLEN = 0x31,
            EV_MUSIC_MARK = 0x40,
            EV_MUSIC_COUNT = 0x41,
            EV_MUSIC_DONE = 0x42,
            EV_NEED = 0x50,
            EV_UNDERRUN = 0x51,
            EV_UNDERRUN_END = 0x52,
            EV_TRACK = 0x53,
            EV_STREAM_ENDED = 0x54,
            EV_BEEP_DONE = 0x60,
        };
        enum Error : uint8_t
        {
            OK = 0,
            E_UNKNOWN = 1,
            E_PARAM = 2,
            E_SLOT = 3,
            E_MEMORY = 4,
            E_BUSY = 5,
            E_DATA = 6,
            E_XFER = 7,
            E_STATE = 8,
            E_NOTREADY = 9,
            E_JAM = 10,
            E_FIRMWARE = 11,
        };
        /// FEATURES ($0F) and FEATURES2 (IDENTIFY's +7).
        static constexpr uint8_t FEAT_TWO_SIDS = 0x01, FEAT_TUNES = 0x02, FEAT_ES5503 = 0x04, FEAT_PCM = 0x08,
                                 FEAT_MP3 = 0x10, FEAT_EQ = 0x20, FEAT_VIS = 0x40, FEAT_MORE = 0x80;
        static constexpr uint8_t FEAT2_TONE = 0x01, FEAT2_SID_MODEL = 0x02, FEAT2_UPDATE = 0x04;

        /// The OO-2's dialect, on the device protocol (oo-2's hw/design.md, "Sound"): revision 3's command and
        /// event numbers kept in the class's ranges, its objects named by handles in card memory, MOD playback
        /// added. Its commands (the protocol's own, $00-$1F, are the base's):
        enum DpCommand : uint8_t
        {
            DP_TUNE_LOAD = 0x20,
            DP_TUNE_PLAY = 0x21,
            DP_TUNE_STOP = 0x22,
            DP_TUNE_PAUSE = 0x23,
            DP_TUNE_RESUME = 0x24,
            DP_TUNE_STATUS = 0x25,
            DP_TUNE_INFO = 0x26,
            DP_SAMPLE_LOAD = 0x30,
            DP_EFFECT_DEF = 0x31,
            DP_EFFECT_LOAD = 0x32,
            DP_PLAY = 0x33,
            DP_VOICE_STOP = 0x34,
            DP_BANK_FREE = 0x35,
            DP_MUSIC_LOAD = 0x40,
            DP_MUSIC_PLAY = 0x41,
            DP_MUSIC_STOP = 0x42,
            DP_MUSIC_PAUSE = 0x43,
            DP_MUSIC_RESUME = 0x44,
            DP_MUSIC_STATUS = 0x45,
            DP_MUSIC_THRESH = 0x46,
            DP_STREAM_OPEN = 0x50,
            DP_STREAM_DATA = 0x51,
            DP_STREAM_END = 0x52,
            DP_STREAM_NEXT = 0x53,
            DP_STREAM_PAUSE = 0x54,
            DP_STREAM_RESUME = 0x55,
            DP_STREAM_FLUSH = 0x56,
            DP_STREAM_STATUS = 0x57,
            DP_STREAM_CLOSE = 0x58,
            DP_BEEP = 0x60,
            DP_BELL = 0x61,
            DP_BOOTSOUND = 0x62,
            DP_BOOT_LOAD = 0x63, ///< the boot sound's object under a handle (BootSeq): a transfer opens
            DP_VOLUME = 0x70,
            DP_MIX = 0x71,
            DP_EQ = 0x72,
            DP_EQ_ALL = 0x73,
            DP_EQ_ON = 0x74,
            DP_VIS = 0x75,
            DP_SIDREGS = 0x76,
            DP_LEVELS = 0x77,
            DP_MOD_LOAD = 0x80,
            DP_MOD_PLAY = 0x81,
            DP_MOD_STOP = 0x82,
            DP_MOD_PAUSE = 0x83,
            DP_MOD_RESUME = 0x84,
            DP_MOD_STATUS = 0x85,
            DP_MOD_INFO = 0x86,
            DP_INFO = 0xA0,
        };
        /// Its events beside revision 3's kinds (which keep their numbers): MOD's.
        static constexpr uint8_t EV_MOD_POSITION = 0x80, EV_MOD_ENDED = 0x81;
        /// Its errors: the protocol's 1-16 (revision 3's 1-9 and 11, E_SLOT the protocol's E_HANDLE), and the
        /// class's own.
        static constexpr uint8_t DP_E_HANDLE = 3, DP_E_JAM = 0x40, DP_E_KIND = 0x41;
        /// MOD_PLAY's flags.
        static constexpr uint8_t MOD_LOOP = 0x01, MOD_NTSC = 0x02, MOD_SMOOTH = 0x04;
        /// DP_FEATURES byte 3 (revision 3's FEATURES2 and the OO-2's): MOD playback, the SNES core (reserved, 0).
        static constexpr uint8_t FEAT2_MOD = 0x08, FEAT2_SNES = 0x10;
        /// DP_FEATURES byte 3's LONG (the OO-2's sound firmware 1.1; oo-2 issue 67): a sample of any length plays whole.
        static constexpr uint8_t FEAT2_LONG = 0x20;
        /// Firmware 1.1's long samples (the OO-2's, dp_sound.h's `fw=1.1`): a sample over 32 KB, the ES5503's
        /// largest table, plays whole, a one-shot to its last byte and a looped one from its start and then its loop
        /// (oo-2's hw/design.md, "Long samples"). Off, as firmware 1.0 and revision 3: its first 32 KB.
        void set_long_samples(bool on) { long_ = on; }
        bool long_samples() const { return long_; }
        /// The firmware's tables of typed objects on the OO-2 (each a handle the host chose): more than 8 MB of
        /// objects of a useful size would need, so a load is refused for want of memory, almost never of a table
        /// (E_MEMORY when one is full). The tunes' last slot is the session's (host_tune()), not a handle's.
        static constexpr unsigned DP_TUNES = 255, DP_SAMPLES = 4096, DP_MUSIC = 1024, DP_MODS = 256, DP_BOOTS = 16;
        /// EFFECT_LOAD's table on the OO-2: received into the card's own memory at the top of card memory (it has
        /// no handle), at most this long: 256 definitions of the longest kind fit.
        static constexpr uint32_t DP_EFFECT_TABLE = 0x10000;

        /// `memsize_units`: the store in 64 KB units (32, 64 or 128: 2, 4 or 8 MB). Powered on.
        explicit SoundFw(SoundFwPort &port, unsigned memsize_units = 128);
        /// The OO-2's: the store is the protocol's card memory (`store`, `size` bytes), its objects handles, its
        /// records the protocol's through `host`. Powered on.
        SoundFw(SoundFwPort &port, uint8_t *store, size_t size, SoundFwHost &host);
        ~SoundFw();
        SoundFw(const SoundFw &) = delete;
        SoundFw &operator=(const SoundFw &) = delete;

        // --- time ----------------------------------------------------------------------------------------
        /// `samples` of the card's clock: due commands run, millisecond steps, the digital path.
        void advance(uint64_t samples);
        uint64_t now() const { return now_; }
        uint32_t ms() const { return static_cast<uint32_t>(now_ / SAMPLES_PER_MS); }

        // --- resets ----------------------------------------------------------------------------------------
        /// Power-on: the store emptied, READY after STARTUP_MS.
        void power_on();
        /// CTRL's RESET or the backplane's /RESET: an open transfer abandoned, both FIFOs emptied, every sound
        /// stopped, the volumes to 255 and the EQ off. The firmware runs on (READY stays); the store keeps its
        /// objects.
        void reset();
        /// FWRESTART: the firmware starts over, READY clear until it is up, the store emptied.
        void restart() { power_on(); }

        // --- the host's side ----------------------------------------------------------------------------
        bool ready() const { return ready_; }
        /// CMD: a record's next byte, at the card time now plus `fraction` millionths of a sample (a front end's
        /// place between two samples; 0 by default). False (dropped) with the FIFO full.
        bool cmd_write(uint8_t b, uint32_t fraction = 0);
        /// Tests: the command latency (LATENCY_US) and the start-up (STARTUP_MS), the model's constants.
        void set_latency_us(uint32_t us) { latency_us_ = us; }
        void set_startup_ms(uint32_t ms) { startup_ms_ = ms; }
        /// Bytes the reply to `cmd` may take (tests hold each command's reply to it).
        static size_t reply_room_for(uint8_t cmd) { return reply_room(cmd); }
        size_t cmd_free() const { return CMD_BYTES - cmd_used_; }
        /// CMDRDY: room for a whole record.
        bool cmd_ready() const { return cmd_free() >= RECORD_MAX; }
        /// EVT: the next byte, taken; 0 with none waiting.
        uint8_t evt_read();
        size_t evt_len() const { return evt_.size(); }
        /// DATA: a byte of the open transfer; false (dropped) with none open.
        bool data_write(uint8_t b);
        bool xfer_open() const { return xfer_.open; }
        uint32_t xleft() const { return xfer_.open ? xfer_.left : 0; }
        uint8_t xtag() const { return xfer_.tag; }
        uint8_t error() const { return error_; }
        bool err() const { return error_ != OK; }
        bool evlost() const { return lost_ != 0; }
        /// ISR's edges, taken by the front end: a transfer took its last byte; the command FIFO had been full
        /// and has room again; the firmware came up.
        bool take_xdone() { return take(xdone_); }
        bool take_cmdroom() { return take(cmdroom_); }
        bool take_ready() { return take(came_up_); }
        uint8_t memsize() const { return static_cast<uint8_t>(memsize_units_); }
        uint8_t features() const;
        /// The running image's version (the built-in one's VERSION_MAJOR.VERSION_MINOR until an update boots).
        uint8_t version_major() const { return slots_[running_].major; }
        uint8_t version_minor() const { return slots_[running_].minor; }
        /// The flash's image slot running (0 A, 1 B), and the one marked to boot next.
        uint8_t running_slot() const { return running_; }
        uint8_t boot_slot() const { return boot_slot_; }
        /// Revision 3's: the parts (SELFTEST's bits: 0 the store, 1 wave RAM, 2 the SIDs, 3 the codec's loop) that a
        /// self-test finds failing, as a card with those faults would.
        void set_faults(uint8_t parts) { faults_ = parts & 0x0F; }
        static constexpr uint32_t FLASH_MS = 50; ///< an image checked and written into its slot

        // --- for tests and the debugger -----------------------------------------------------------------
        size_t store_bytes() const { return store_size_; }
        /// The SIDs a tune holds: bit 0 SID A, bit 1 SID B.
        uint8_t tune_chips() const { return tune_.chips; }
        enum TuneState : uint8_t
        {
            T_STOPPED = 0,
            T_STARTING = 1,
            T_PLAYING = 2,
            T_PAUSED = 3,
            T_STALLED = 4,
            T_JAMMED = 5,
            T_ENDED = 6,
        };
        uint8_t tune_state() const { return tune_.state; }
        /// Tests: the clock the tune plays at, NTSC or PAL (TUNE_PLAY's flags, or else the file's).
        bool tune_ntsc() const { return tune_.ntsc; }
        /// The digital path's mix sources (MIX): tunes, music, effects, streams, the beep.
        enum Source : uint8_t
        {
            SRC_TUNES = 0,
            SRC_MUSIC = 1,
            SRC_EFFECTS = 2,
            SRC_STREAMS = 3,
            SRC_BEEP = 4,
            SOURCES = 5,     ///< revision 3's sources (MIX's)
            SRC_MOD = 5,     ///< the OO-2's MOD player (its MIX's 5)
            MIX_SOURCES = 6, ///< the OO-2's sources
        };
        /// set_tap()'s source for the card's output.
        static constexpr uint8_t TAP_OUT = 0xFF;
        /// Tests: the card's output (after the EQ and the volumes), signed 16-bit frames at 48 kHz, kept until
        /// taken; with `source` a source (below MIX_SOURCES), that source alone before the mix instead.
        void set_tap(bool on, uint8_t source = TAP_OUT)
        {
            tap_on_ = on;
            tap_source_ = source;
            tap_.clear();
        }
        std::vector<int16_t> take_tap()
        {
            std::vector<int16_t> out;
            out.swap(tap_);
            return out;
        }
        /// The output for the host: signed 16-bit frames at 48 kHz since the last call, appended (at most a
        /// second is kept).
        void take_output(std::vector<int16_t> &out);
        /// The ADC's samples so far into the firmware's queue (a front end's, before it restarts them).
        void pull_adc() { port_.adc_take(adc_); }
        /// Tests: each stream's frames as they play, at the stream's own rate before any resampling (a TRACK's
        /// join continuing the same list), signed 16-bit, left then right; underruns' silence not in it.
        void set_stream_tap(bool on)
        {
            stream_tap_on_ = on;
            stream_tap_.clear();
        }
        std::vector<int16_t> take_stream_tap()
        {
            std::vector<int16_t> out;
            out.swap(stream_tap_);
            return out;
        }
        enum StreamState : uint8_t
        {
            S_IDLE = 0,
            S_BUFFERING = 1,
            S_PLAYING = 2,
            S_PAUSED = 3,
            S_UNDERRUN = 4,
            S_ENDED = 5,
            S_BAD_FORMAT = 0x80,
            S_NO_SYNC = 0x81,
        };
        uint8_t stream_state(unsigned s) const { return streams_[s % STREAMS].state; }
        /// A stream's ring in the store, bytes.
        size_t stream_ring(unsigned s) const { return rings_[s % STREAMS].len; }
        /// Tests: the bytes in a stream's ring not yet played (STREAM_STATUS's +5-8).
        size_t stream_buffered(unsigned s) const
        {
            const Stream &st = streams_[s % STREAMS];
            return static_cast<size_t>(st.wr - st.rd);
        }
        /// Tests: the last NEED stream `s` sent since it opened: the ms buffered it said (+11-14), its urgent flag
        /// (+15 bit 0), and how many NEEDs it has sent.
        struct NeedSent
        {
            uint32_t ms{0};
            bool urgent{false};
            uint32_t count{0};
        };
        NeedSent last_need(unsigned s) const { return streams_[s % STREAMS].last_need; }
        /// Tests: the STREAM_DATA records for stream `s` the card has had since it opened, taken or refused (each
        /// should answer one of its NEEDs, last_need().count).
        uint32_t stream_data_records(unsigned s) const { return streams_[s % STREAMS].data_records; }
#ifdef EMU_FAULT_HOOKS
        /// Test-only (SoundCard3::inject_need): a NEED for stream `s` put on the event FIFO now, whether or not the
        /// stream is open, as one the firmware sent just before a reset closed it would be read after the reset:
        /// `room` bytes free, nothing buffered, urgent. Stamped and masked as any event; nothing else changes.
        void inject_need(uint8_t s, uint32_t room);
#endif
        /// Tests: every stream's underruns since power-on (STREAM_STATUS's +19-20 are one stream's,
        /// from its open).
        uint64_t underruns_total() const { return underruns_total_; }
        /// The voice manager's voices: the SIDs' six (A's 0-2, B's 3-5) and the ES5503's sixteen (each two
        /// oscillators, a pair for the pan), and who has each.
        enum VoiceUse : uint8_t
        {
            V_FREE = 0,
            V_EFFECT = 1,
            V_MUSIC = 2,
        };
        static constexpr unsigned SID_VOICES = 6, DOC_VOICES = 16, VOICES = SID_VOICES + DOC_VOICES;
        uint8_t voice_use(unsigned v) const { return voices_[v % VOICES].use; }
        uint8_t voice_handle(unsigned v) const { return voices_[v % VOICES].handle; }
        /// Wave RAM's use as the store's cache: the sample slots there now.
        unsigned cached_samples() const;
        enum MusicState : uint8_t
        {
            M_STOPPED = 0,
            M_PLAYING = 1,
            M_PAUSED = 2,
        };
        uint8_t music_state() const { return seq_.state; }
        /// The notes waiting (not yet begun), on every voice, in the block playing and those queued.
        uint32_t notes_waiting() const;
        bool music_tone_on() const { return mtone_.on; }
        /// The emulator's session (Play .sid in the WebUI), outside the bus and its records: a `.sid` file into
        /// tune slot 3 and its song played (0: the file's start song), as TUNE_LOAD and TUNE_PLAY would, with no
        /// reply; a song of it again; stopped. @return OK, or an error with `why` in words. On the OO-2 the tune
        /// is the firmware's own, not a handle (TUNE_STATUS says tune 0), and takes no card memory.
        uint8_t host_tune(const std::vector<uint8_t> &file, unsigned song, std::string &why);
        uint8_t host_song(unsigned song, std::string &why);
        void host_stop();
        /// A tune plays: starting, playing or stalled (TUNE_STATUS's state).
        bool tune_playing() const { return tune_.state == T_STARTING || tune_.state == T_PLAYING || tune_.state == T_STALLED; }
        bool beeping() const { return tone_.left > 0; }
        /// Tests: the EQ's gains (0 the preamp, 1-10 the bands, signed half-dB) and its enable; the master volumes.
        int8_t eq_gain(unsigned i) const { return eq_gain_[i % eq_gain_.size()]; }
        bool eq_enabled() const { return eq_on_; }
        uint8_t volume_left() const { return vol_l_; }
        uint8_t volume_right() const { return vol_r_; }
        bool boot_sound_playing() const { return boot_.active; }
        /// Anything sounding: a voice in use (an effect's, or the music's while it plays), a stream playing, BEEP or
        /// BELL, a tune, the music playing or its tone, the boot sound. Paused music is quiet, as a paused stream is:
        /// its voices are held silent until MUSIC_RESUME. Read-only, for a test that waits until the card is quiet
        /// (ooe-6502 issue 85).
        bool sounding() const;
        size_t store_free() const;
        uint32_t events_lost() const { return lost_; }
        /// Tests: MIX's level for `source` (below MIX_SOURCES; 255 at power-on), and the EVENTS mask (0xFF at
        /// power-on).
        uint8_t mix_level(unsigned source) const { return mix_[source % MIX_SOURCES]; }
        uint8_t event_mask() const { return mask_; }

        // --- an object in the store ---------------------------------------------------------------------
        struct Object
        {
            bool used{false};
            size_t at{0}, len{0}; ///< its run in the store
            uint32_t crc{0};      ///< of the bytes as they came
            bool loading{false};  ///< its transfer is open
        };

    private:
        struct Transfer
        {
            bool open{false};
            uint8_t cmd{0}, tag{0}, slot{0};
            uint32_t len{0}, left{0};
            Object *obj{nullptr};
            Crc32 crc;
            bool done{false}; ///< the last byte came; XFERDONE at the next sample
        };
        struct Pending
        {
            std::vector<uint8_t> rec;
            uint64_t due{0};
            uint8_t refused{OK}; ///< refused at the door (E_UNKNOWN, E_PARAM): answered so, in its turn
        };
        static bool take(bool &f)
        {
            const bool was = f;
            f = false;
            return was;
        }

        void step();        ///< one sample
        void run_commands();
        void ms_step();
        /// The record at the FIFO's head: whole, due, and its reply has room. Runs it and @return true.
        bool run_one();
        /// The command's parameter count, or -1 for any (checked by the command), -2 for not a command.
        static int params_for(uint8_t cmd);
        /// Bytes a reply to `cmd` may take (its results and the reply's own 4).
        static size_t reply_room(uint8_t cmd);
        /// The object a command waits on while its transfer is open, or null.
        Object *waits_on(const std::vector<uint8_t> &rec);
        void execute(const std::vector<uint8_t> &rec);

        // events
        void reply(uint8_t tag, uint8_t status, const std::vector<uint8_t> &results = {});
        /// An event of `kind` for `object` with `payload`, stamped; lost (counted) without room or when masked.
        void event(uint8_t kind, uint16_t object, const std::vector<uint8_t> &payload = {});
        size_t evt_room() const { return EVT_BYTES - evt_.size(); }

        // the store
        std::optional<size_t> allocate(size_t len);
        void free_object(Object &o);
        Object *object(uint8_t kind, uint8_t slot);
        void stop_all();
        void free_all();

        // transfers
        uint8_t open_transfer(uint8_t cmd, uint8_t tag, uint8_t slot, uint32_t len, Object &o);
        /// Whether a load of `len` into `o` would be taken: E_XFER (one is open), E_MEMORY (no room, o's own run
        /// counted free), or OK. Checked before a load changes anything, so a refusal leaves the slot as it was.
        uint8_t check_open(uint32_t len, Object &o);
        /// A stream chunk's bytes kept if its transfer ends now: those already played.
        uint64_t chunk_kept() const;
        void finish_transfer();
        void abort_transfer();

        SoundFwPort &port_;
        unsigned memsize_units_;
        std::vector<uint8_t> own_store_; ///< revision 3's store, the firmware's own
        uint8_t *store_{nullptr};        ///< the store: own_store_'s, or the OO-2's card memory
        size_t store_size_{0};
        uint64_t now_{0};
        bool ready_{false};
        uint64_t ready_at_{0};
        bool came_up_{false}, xdone_{false}, cmdroom_{false}, cmd_was_full_{false};
        size_t cmd_used_{0};          ///< the command FIFO's bytes: the partial record and the whole ones waiting
        std::deque<Pending> records_; ///< whole records, waiting their turn
        std::vector<uint8_t> partial_;
        std::deque<uint8_t> evt_;
        uint8_t error_{OK};
        size_t running_room_{0}; ///< the reply room of the record running, kept from its own events until its reply
        uint32_t latency_us_{LATENCY_US}, startup_ms_{STARTUP_MS};
        uint32_t lost_{0};
        uint64_t underruns_total_{0}; ///< underruns_total()'s
        uint8_t mask_{0xFF};
        Transfer xfer_;
        // The typed objects' tables, by slot: revision 3's sizes (TUNE_SLOTS, SAMPLE_SLOTS, MUSIC_SLOTS), or the
        // OO-2's (DP_TUNES, DP_SAMPLES, DP_MUSIC), whose slots the handles name (dp_objs_).
        std::vector<Object> tunes_;
        std::vector<Object> samples_;
        std::vector<Object> music_;
        Object effects_{};
        std::array<Object, STREAMS> chunks_{}; ///< each stream's last chunk, for CHECKSUM
        Object image_{};                       ///< a firmware image received
        std::vector<std::optional<SidFile>> files_; ///< each tune slot's header, once checked

        struct Tune
        {
            uint8_t state{0}; ///< TuneState
            uint8_t slot{0}, chips{0};
            uint16_t song{0};
            bool has_play{false}, first{false}, ntsc{false};
            uint8_t held_state{0};      ///< the state a pause left
            uint32_t played_ms{0};      ///< paused time out
            uint32_t length_ms{0}, fade_ms{0};
            uint32_t quiet_ms{0};       ///< since the last play call (or the start, before the first)
            uint64_t calls{0};
        };
        Tune tune_;
        uint8_t sid_model_{1}; ///< IDENTIFY's: the chips' model as a tune last set it (1 6581, the jumper's at first; 2 8580)

        // --- streams ------------------------------------------------------------------------------------------
        static constexpr uint32_t CHUNK_DEFAULT = 32 * 1024, PREBUFFER_DEFAULT = 500, URGENT_MS = 1000;
        static constexpr size_t RING_MOST = 4u << 20; ///< a ring at most 4 MB, at most half the store free
        struct Mp3;
        struct Stream
        {
            uint8_t state{0};
            bool open{false}, paused{false}, ended{false}, need_out{false}, queued{false}, underrun{false};
            bool end_pending{false};   ///< STREAM_END came while its chunk was coming: the end at the chunk's end
            uint64_t chunk_start{0};   ///< wr where the chunk coming began
            uint64_t missed_now{0};    ///< frames missed in the underrun now (UNDERRUN_END's)
            uint8_t codec{0}, fmt{0};
            uint32_t rate{0}, chunk{CHUNK_DEFAULT}, prebuffer_ms{PREBUFFER_DEFAULT};
            int next{-1};          ///< the stream that follows it (STREAM_NEXT)
            uint64_t rd{0}, wr{0}; ///< the ring's bytes read and written, from the start
            uint64_t frames{0}, missed{0};
            uint16_t underruns{0}, kbps{0};
            uint64_t phase{0};     ///< x 48,000: where the output is between prev and cur
            int16_t prev[2]{0, 0}, cur[2]{0, 0};
            std::shared_ptr<Mp3> mp3;
            NeedSent last_need{}; ///< last_need()'s
            uint32_t data_records{0}; ///< stream_data_records()'s
        };
        std::array<Stream, STREAMS> streams_{};
        std::array<Object, STREAMS> rings_{};
        bool stream_tap_on_{false};
        std::vector<int16_t> stream_tap_;
        std::vector<uint8_t> mp3_scratch_;
        uint8_t open_stream(const uint8_t *p);
        void close_stream(unsigned s);
        void reset_decoder(Stream &st);
        size_t frame_bytes(const Stream &st) const;
        uint32_t buffered_ms(const Stream &st) const;
        uint8_t ring_byte(unsigned s, uint64_t at) const;
        /// The next frame of stream `s` (or the stream that follows it) into `out`: false if none has come yet.
        bool next_frame(unsigned &s, int16_t out[2]);
        bool decode_mp3(unsigned s);
        /// One output frame of stream `s` added to `out`. @return the stream it ended on (another, after a join)
        unsigned stream_frame(unsigned s, float out[2]);
        void streams_ms();

        // --- the digital path ---------------------------------------------------------------------------
        void mix_frame();
        void tone_start(uint32_t hz, uint32_t ms, uint8_t volume);
        struct Tone
        {
            double phase{0}, step{0};
            float amp{0};
            uint64_t left{0}; ///< samples to go
        };
        Tone tone_;
        std::vector<float> adc_;      ///< the ADC's samples waiting (A, B)
        size_t adc_at_{0};            ///< the pair next
        uint64_t adc_phase_{0};       ///< in 1/48,000ths of an ADC sample
        float adc_now_[2]{0, 0}, adc_prev_[2]{0, 0};
        float hp_in_[2]{0, 0}, hp_out_[2]{0, 0};
        std::array<uint8_t, MIX_SOURCES> mix_{255, 255, 255, 255, 255, 255};
        uint8_t vol_l_{255}, vol_r_{255};
        std::array<int8_t, 11> eq_gain_{};
        bool eq_on_{false};
        BusEq eq_;
        BusVis vis_;
        std::array<uint8_t, BusVis::PAGE> vis_page_{};
        bool tap_on_{false};
        uint8_t tap_source_{TAP_OUT};
        std::vector<int16_t> tap_;
        std::deque<int16_t> out_;
        void reset_path(); ///< volumes 255, the EQ off and flat, the tone stopped

        // --- the sound bank --------------------------------------------------------------------------------
        struct Sample
        {
            uint32_t rate{0}, loop_start{0}, loop_end{0};
            uint8_t flags{0};
            bool ready{false};          ///< XFERDONE checked and converted
            // wave RAM: a cached table of 256 << size bytes at page (0-511), or none
            int page{-1};
            uint8_t size{0};
            uint64_t used{0};           ///< for the LRU
        };
        struct EffectDef
        {
            uint8_t kind{0xFF};         ///< 0 a SID effect, 1 a sample; 0xFF none
            std::vector<uint8_t> def;   ///< as EFFECT_DEF had it, after the kind
        };
        struct Voice
        {
            uint8_t use{V_FREE};
            uint8_t handle{0}, effect{0}, prio{0};
            uint64_t order{0};          ///< when it was given: the oldest is stolen first
            // a SID effect's player
            unsigned step{0};
            uint32_t step_ms{0};        ///< left in the step
            int32_t freq{0};            ///< Hz x 16, the definition's (the step's, swept)
            double ratio{1.0};          ///< PLAY's pitch offset, 2^(cents / 1200), on every step and sweep
            int32_t pw{0};
            // a sample's player
            int sample{-1};
            uint8_t vol{0}, pan{128};
            uint32_t env_ms{0};         ///< since the start
            uint32_t attack{0}, hold{0}, release{0};
            bool releasing{false};
            uint32_t release_ms{0};
            bool looped{false};
        };
        std::vector<Sample> sample_info_;
        std::array<EffectDef, EFFECTS> effects_def_{};
        std::array<Voice, VOICES> voices_{};
        uint64_t voice_order_{0}, cache_clock_{0};
        uint8_t next_handle_{1};
        std::array<bool, 512> wave_pages_{}; ///< wave RAM's 256-byte pages in use by the cache and the rings
        // Long samples (firmware 1.1, long_): a voice playing a sample over LONG_FROM bytes, or a looped play of one
        // whose loop starts after its first byte (its opening plays once, which a table of the loop can't), has a ring
        // of its own in wave RAM, a table (Ring::size) its oscillators run through free, refilled a
        // millisecond at a time behind them from the store: the sample's bytes, then its loop's again and again (a
        // looped one), or a $00 after its last (a one-shot), which halts them. The chip loops a free-running table by
        // taking its size less one off the index, so the ring's period is that, and its first and last bytes are the
        // same place in it.
        static constexpr size_t LONG_FROM = 32768;
        // A long sample's ring is 8 KB (RING_SIZE); a short one's is sized as cache_sample() sizes a table, from the
        // bytes it plays, its loop end (the next power of two, 1 KB at least, 8 KB at most: ring_size()), so a short
        // looped sample's voices fit in wave RAM, and are taken over, as firmware 1.0's do.
        static constexpr uint8_t RING_SIZE = 5; ///< 8 KB
        struct Ring
        {
            int page{-1};              ///< its wave RAM, or none
            uint8_t size{RING_SIZE};   ///< the chip's table size: 256 << size bytes, 1 << size pages
            uint32_t period() const { return (256u << size) - 1; } ///< bytes of the sample a pass
            uint64_t fed{0};   ///< the sample's bytes put into it, from its start (the loop's repeats counted on)
            uint64_t wraps{0}; ///< the oscillators' passes through it
            uint32_t last{0};  ///< the index they were at, the last feed
        };
        std::array<Ring, VOICES> doc_rings_{};
        bool long_{false};
        /// long_, and the sample over LONG_FROM or, played looped, its loop starting after its first byte: on a ring.
        bool long_sample(unsigned slot, bool looped) const;
        uint8_t ring_size(unsigned slot) const; ///< the table size of a voice's ring for the sample
        /// `pages` free pages of wave RAM at a place of their size, the least recently used samples no voice plays
        /// put out for room (`keep` never): the first page, or -1.
        int wave_room(unsigned pages, int keep);
        void ring_release(unsigned v);
        /// Voice `v`'s ring from its top: the sample from its start, fed as far as the ring holds.
        void ring_restart(unsigned v);
        /// Voice `v`'s ring fed up to a period ahead of its oscillators (a little less); `from_top`, halted, to start
        /// from the ring's first byte.
        void ring_feed(unsigned v, bool from_top = false);
        /// Every ring given up, its voice's oscillators halted (wave RAM emptied under them).
        void ring_drop_all();
        bool doc_all_{false};                ///< the ES5503 set for all 32 oscillators (the bank's)
        uint32_t sid_clock() const { return tune_.ntsc ? 1'022'727u : 985'248u; }
        bool sid_voice_free_for(unsigned v) const; ///< not a tune's chip, not music's
        int give_voice(bool sid, uint8_t prio, uint8_t &stolen_handle, uint8_t &stolen_effect);
        void free_voice(unsigned v, bool done_event);
        uint8_t doc_channel(unsigned v, unsigned q) const; ///< oscillator q's channel bits for voice v
        void silence_voice(unsigned v);
        int32_t pitched(const Voice &x) const { return static_cast<int32_t>(x.freq * x.ratio); } ///< Hz x 16 played
        uint8_t play_effect(const uint8_t *p, uint8_t &handle);
        /// The sample into wave RAM for a voice (`voice` if known), played `looped` or not: a table of it, or a long
        /// sample's room for a ring.
        bool cache_sample(unsigned slot, bool looped, int voice = -1);
        void sid_step(unsigned v);
        void voices_ms();
        void write_sid_freq(unsigned v, int32_t hz16);
        void doc_voice_start(unsigned v, unsigned slot, uint32_t rate);
        void doc_voice_volume(unsigned v, uint32_t level); ///< level 0-255 of the voice's volume, by its pan
        void stop_voices_on_chips(uint8_t chips);
        bool parse_effect(uint8_t effect, uint8_t kind, const uint8_t *def, size_t n);

        // --- music --------------------------------------------------------------------------------------------
        struct Instrument
        {
            uint8_t b[8]{};             ///< as the block has it: +0 the source (0 SID, 1 sample, 2 tone), ...
        };
        struct Entry
        {
            uint8_t kind{0}, voice{0};
            uint32_t freq16{0};         ///< Hz x 16 (a note's, worked out)
            uint32_t len{0}, gate{0};   ///< µs
            uint8_t value{0};           ///< a volume's, a marker's
            Instrument inst;
        };
        struct Block
        {
            uint8_t mask{0};
            std::array<Instrument, 8> inst{};
            std::vector<Entry> entries;
            std::array<uint32_t, 8> notes{}; ///< note, frequency and rest entries a voice
        };
        std::vector<std::optional<Block>> blocks_;
        struct MusicVoice
        {
            int phys{-1};               ///< its voice in voices_ (a SID's or the ES5503's), or -1 the tone voice
            bool tone{false};
            Instrument inst;
            uint8_t vol{255};
            std::vector<uint32_t> order; ///< its entries' places in the block, in order
            size_t pos{0};
            uint64_t next_us{0};        ///< when its next entry begins
            uint64_t gate_off_us{0};
            bool gated{false}, done{false};
            bool doc_held{false};       ///< an ES5503 note halted by MUSIC_PAUSE, to start again on resume
            uint32_t waiting{0};        ///< its notes not yet begun
        };
        struct Music
        {
            uint8_t state{M_STOPPED};
            int slot{-1};
            bool free_when_done{false};
            std::deque<std::pair<uint16_t, bool>> queue; ///< blocks waiting: slot, free when done
            std::array<MusicVoice, 8> v{};
            uint64_t paused_at{0};
            uint64_t played_us{0}, started_us{0};
            uint32_t thresh{0};
        };
        Music seq_;
        struct MusicTone
        {
            bool on{false};
            double phase{0}, step{0};
            float amp{0};
        };
        MusicTone mtone_;
        uint64_t now_us() const { return now_ * 125 / 6; } ///< the card's clock in µs (48 kHz samples: 20.83 µs)
        uint8_t parse_block(unsigned slot);
        uint8_t start_block(uint16_t slot, bool free_when_done);
        void stop_music();
        void music_tick();
        void music_entry(unsigned lv, const Entry &e, uint64_t at);
        void music_gate(unsigned lv, bool on);
        void music_instrument(unsigned lv, const Instrument &in);
        uint32_t queued_notes(unsigned lv) const;

        // --- the flash's images ------------------------------------------------------------------------------
        struct Image
        {
            bool valid{false};
            uint8_t major{0}, minor{0};
            uint16_t build{0};
        };
        /// The slots live in the card (its flash): power-on, FWRESTART and /RESET keep them.
        std::array<Image, 2> slots_{{{true, VERSION_MAJOR, VERSION_MINOR, BUILD}, {}}};
        uint8_t running_{0}, boot_slot_{0};
        uint32_t fw_pending_ms_{0};
        Image fw_new_{};          ///< the image being written (FLASH_MS), into fw_new_slot_ when the write ends
        uint8_t fw_new_slot_{0};
        uint8_t fw_status_{0}, fw_major_{0}, fw_minor_{0};
        uint8_t faults_{0};
        uint8_t check_image(Image &out) const;

        // --- the boot sound (a BootSeq's, as docsnd.s's ES5503 player played it) ------------------------
        /// Revision 3's: the object in the card's own flash (bootsound_image.h), parsed once. Not the OO-2's:
        /// its card plays the boot sound only from a handle the ROM loaded.
        static const BootSeq &flash_boot();
        BootSeq boot_seq_;   ///< the sequence playing (a copy: freeing its handle can't pull it away)
        uint16_t boot_h_{0}; ///< the OO-2: the handle it plays from
        struct BootSound
        {
            bool active{false};
            uint32_t started_ms{0}, ticks{0};
            uint8_t tick{0}, mode{0}, run{0};
            uint16_t frame{0};
            std::array<uint16_t, 6> fc{}, fd{}, vl{}, dl{}, vr{}, dr{};
        };
        BootSound boot_;
        /// The boot sound from the top: `s`'s sequence, its samples at `object` + s.wave_at into wave RAM.
        void boot_start(const BootSeq &s, const uint8_t *object);
        void boot_halt(); ///< stopped now: its oscillators halted (MEM_FREE of its handle)
        void boot_tick();
        void boot_frame();
        void boot_voice(unsigned x, uint8_t idx);
        void boot_write(unsigned x);
        void boot_ctl(unsigned x, uint8_t a);
        void tune_ms();
        void stop_tune(uint8_t state);
        uint8_t play_tune(const uint8_t *p);
        static constexpr uint32_t STALL_MS = 2000, FIRST_CALL_MS = 10000;

    public:
        // --- the OO-2's dialect (sound_fw_dp.cpp): called by its front end, dp_sound.h ----------------------
        /// On the device protocol (the second constructor's).
        bool dp() const { return host_ != nullptr; }
        /// A class command ($20-$EF) as the base took it, now: its status and its results.
        uint8_t dp_command(uint8_t op, const uint8_t *args, uint8_t len, uint8_t tag, std::vector<uint8_t> &results);
        /// The longest arguments a class command takes (-1: not one); its results; whether it opens a transfer.
        static int dp_args(uint8_t op);
        static unsigned dp_results(uint8_t op);
        static bool dp_opens(uint8_t op);
        /// The handles a class command names (the base waits for a transfer into one).
        void dp_names(uint8_t op, const uint8_t *args, std::vector<uint16_t> &out) const;
        /// A load's transfer ended with `status`: what came checked (E_DATA if it isn't one), XFERDONE's
        /// results after its count appended; a load that failed leaves its handle free.
        void dp_loaded(uint8_t op, uint16_t h, uint8_t &status, std::vector<uint8_t> &more);
        /// Handle `h` is being freed: the object it was let go of, stopped first if it plays.
        void dp_freed(uint16_t h);
        /// The object kind handle `h` is (0: none, a plain handle or no handle).
        uint8_t dp_kind(uint16_t h) const;
        /// CHECKSUM's whole object: the bytes its load took (0: not an object).
        uint32_t dp_extent(uint16_t h) const;
        /// /RESET, CTRL's RESET, FWRESTART: every sound stopped, the volumes 255, the EQ off, the event mask
        /// the base's; a load under way dropped (its handle freed).
        void dp_reset();
        /// The protocol's STOP: every sound stopped.
        void dp_stop() { stop_all(); stop_mod(false); }
        /// Card memory emptied (FWRESTART, power-on): every object gone.
        void dp_empty();
        /// The MOD player (tests).
        const ModPlayer &mod_player() const { return mod_; }
        /// The objects' kinds (dp_kind()).
        enum DpKind : uint8_t
        {
            K_NONE = 0,
            K_TUNE = 1,
            K_SAMPLE = 2,
            K_MUSIC = 3,
            K_STREAM = 4,
            K_MOD = 5,
            K_BOOT = 7,    ///< the boot sound (BOOT_LOAD's, BootSeq)
            K_EFFECTS = 6, ///< EFFECT_LOAD's table, under no handle
        };

    private:
        struct DpObj
        {
            uint8_t kind{K_NONE};
            uint16_t slot{0};
            uint32_t at{0};  ///< its card address
            uint32_t len{0}; ///< the bytes its load took
            bool loading{false};
        };
        void size_tables(unsigned tunes, unsigned samples, unsigned music);
        void dp_event(uint8_t kind, uint16_t object, const std::vector<uint8_t> &payload);
        uint16_t dp_handle_of(uint8_t kind, unsigned slot) const;
        int dp_free_slot(uint8_t kind) const;
        uint8_t dp_load(uint8_t op, uint16_t h, uint32_t len, uint8_t kind, int slot);
        uint8_t dp_play_tune(const uint8_t *a, uint8_t tag);
        uint8_t dp_stream(uint8_t op, const uint8_t *a, uint8_t tag, std::vector<uint8_t> &results);
        uint8_t dp_music_play(const uint8_t *a, uint8_t tag);
        uint8_t dp_mod_play(const uint8_t *a, uint8_t tag);
        void dp_release(uint16_t h);
        void dp_drop(uint16_t h); ///< the object under `h` let go, its handle left to the caller
        bool dp_parse_effect(uint8_t effect, uint8_t kind, const uint8_t *def, size_t n);
        /// An effect's sample slot (rev3: its definition's +0; the OO-2: its handle's), or -1.
        int effect_sample(uint8_t effect) const;
        /// A music instrument's sample slot, note and loop byte (the OO-2's has a handle where rev3's slot was).
        int inst_sample(const Instrument &in) const;
        uint8_t inst_note(const Instrument &in) const { return host_ ? in.b[3] : in.b[2]; }
        uint8_t inst_loop(const Instrument &in) const { return host_ ? in.b[4] : in.b[3]; }
        /// A sample's byte `i` as the ES5503 wants it (the OO-2 keeps the bytes as they came, so converts here).
        uint8_t wave_byte(const Sample &s, size_t at) const;
        void stop_mod(bool ended);
        void mod_frame(float out[2]);
        uint8_t execute_captured(uint8_t cmd, const std::vector<uint8_t> &params, uint8_t tag, std::vector<uint8_t> &results);

        SoundFwHost *host_{nullptr};
        std::map<uint16_t, DpObj> dp_objs_;            ///< the handles that are objects
        std::vector<uint16_t> tune_h_, sample_h_, music_h_; ///< each slot's handle (0: none)
        std::array<uint16_t, STREAMS> stream_h_{};
        std::vector<uint8_t> music_tag_;               ///< each block's MUSIC_PLAY's tag
        std::array<uint16_t, EFFECTS> effect_h_{};     ///< each sample effect's sample handle
        std::map<uint16_t, ModSong> mods_;             ///< the MODs loaded, by handle
        std::map<uint16_t, BootSeq> boots_;            ///< the boot sounds loaded, by handle
        uint8_t tune_tag_{0}, thresh_tag_{0}, beep_tag_{0}, mod_tag_{0};
        uint8_t beep_next_tag_{0}; ///< the BEEP or BELL starting: its tag, beep_tag_'s once the one it replaced is answered
        std::array<uint8_t, STREAMS> stream_tag_{}, next_tag_{};
        std::array<uint8_t, 256> voice_tag_{};         ///< each voice's PLAY's tag
        bool capture_{false};                          ///< reply() into dp_status_ and dp_results_
        uint8_t dp_status_{0};
        std::vector<uint8_t> dp_results_;
        std::vector<uint8_t> dp_xfer_; ///< finish_transfer()'s XFERDONE payload, taken by dp_loaded()
        uint8_t effect_first_{0};      ///< EFFECT_LOAD's first effect
        // the MOD player
        ModPlayer mod_;
        uint16_t mod_h_{0};
        uint32_t mod_frames_{0};                       ///< played, paused time out
        uint32_t mod_len_ms_{0}, mod_fade_ms_{0};
    };
} // namespace ooe::emu
