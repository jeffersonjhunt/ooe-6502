/**
 * @file test_oodos_card.cpp
 * @brief OODOS's card and cpmtools, both ways (hw/oodos.md, "Testing").
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * sd/oodos.sparse is made by cpmtools, mkfs.fat and mtools
 * (oodos/tools/make_card.sh): /BOOT.BIN (OOLDR, which test_oodos_boot
 * boots), /OODOS/DRIVES.TXT, and /OODOS/A.IMG and B.IMG, oodos-8m drives. Here the emulated card reads DRIVES.TXT strictly, by
 * its grammar (hw/oodos.md, "Drives"), and mounts A.IMG as unit 1 with its
 * own MOUNT, as OODOS will; the n-th sector of block b, at LBA
 * b x (BLS / 512) + n (512-byte sectors, no boot tracks), holds each
 * directory entry, SFCB stamp and record where cpmtools put them. Drive is a
 * test oracle for that addressing, following the DPB worked out from
 * oodos/diskdefs, not a file system.
 *
 * The other way, OODOS's BDOS makes a file on A:: the card booted in a
 * Session as its owner would (C80CR, OOLDR, OODOS.SYS) and WRITEOO1.COM,
 * on the card, run at the CCP's prompt; with OODOS_CARD_OUT set the card is
 * saved there for oodos/test/interop.sh to check with cpmtools.
 * OODOS_CARD_FAULT=alloc, =stamp or =stamp-zero has a stand-in writer make
 * the file instead, wrong on purpose, to see this test and interop.sh fail.
 * write_on_the_oo1() is the seam. The CCP's ERA and REN (phase 4a) and the
 * utilities on A: (phase 4b1: ERASE, RENAME, SET, INITDIR) change A: through
 * the CCP the same way, the cards saved by OODOS_CCP_OUT, OODOS_UTILS_OUT,
 * OODOS_PIP_OUT, OODOS_RSX_OUT and OODOS_SUBMIT_OUT for interop.sh --ccp, --utils,
 * --pip, --rsx (phase 5b: GENCOM and PUT) and --submit (5c: PROFILE.SUB at boot);
 * OODOS_APPLE_OUT, PIP's copies onto the card's /DISKS/CPM.DSK as C:, for --apple (6b).
 *
 * A binary file's byte i is ((i >> 7) * 31 + i * 7 + seed) & 0xFF, as
 * make_card.sh and interop.sh have it.
 */

#include "harness.h"
#include "test_support.h"
#include "sd_images.h"

#include "sd_card.h"
#include "sd_media.h"
#include "session.h"

#include <algorithm>
#include <array>
#include <functional>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    constexpr uint64_t HZ = BARE_HZ; ///< a bare card's CPU clock: 35 master ticks a cycle
    /// A bare card's time on, as a bus would bring it (Timeline::DEFAULT_TICKS a cycle), until `done(STATUS)`
    /// holds: to its next event while it has one (a command at work), else a cycle at a time (its start-up, which
    /// is a time, not an event), at most `limit` cycles, which only bound a failure. @return whether it holds
    bool settle(SdCard &card, const std::function<bool(uint8_t)> &done, uint64_t limit = ms_ceil(1000).at(HZ))
    {
        const timebase::Tick end = card.now() + limit * Timeline::DEFAULT_TICKS;
        while (!done(card.peek(SdCard::STATUS)) && card.now() < end)
        {
            const timebase::Tick next = card.next_event();
            card.advance_to(next != Device::NO_EVENT && next > card.now() ? std::min(next, end)
                                                                          : card.now() + Timeline::DEFAULT_TICKS);
        }
        return done(card.peek(SdCard::STATUS));
    }
    /// The card's command done, or its data ready.
    bool settled(uint8_t st) { return (st & SdCard::DATA_READY) || !(st & SdCard::BUSY); }
    constexpr size_t SECTOR = SdCard::SECTOR;
    constexpr unsigned RECORD = 128, ENTRY = 32;
    const std::string CARD = "oodos.sparse";

    uint8_t pattern(unsigned seed, size_t i) { return static_cast<uint8_t>(((i >> 7) * 31 + i * 7 + seed) & 0xFF); }
    std::vector<uint8_t> pattern_file(unsigned seed, size_t size)
    {
        std::vector<uint8_t> b(size);
        for (size_t i = 0; i < size; ++i)
            b[i] = pattern(seed, i);
        return b;
    }
    /// A CP/M text file as make_card.sh writes one: CR LF lines, ^Z to the end of the last record.
    std::vector<uint8_t> text_file(const std::vector<std::string> &lines)
    {
        std::vector<uint8_t> b;
        for (const std::string &l : lines)
        {
            b.insert(b.end(), l.begin(), l.end());
            b.push_back('\r');
            b.push_back('\n');
        }
        b.resize(b.size() + RECORD - b.size() % RECORD, 0x1A);
        return b;
    }

    /// CP/M 3's date stamp: days, 1 January 1978 being day 1, then the hour and minute in BCD.
    std::array<uint8_t, 4> stamp(unsigned y, unsigned m, unsigned d, unsigned hour, unsigned minute)
    {
        static const unsigned DAYS[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        auto leap = [](unsigned year) { return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0); };
        unsigned days = d;
        for (unsigned year = 1978; year < y; ++year)
            days += leap(year) ? 366 : 365;
        for (unsigned month = 1; month < m; ++month)
            days += DAYS[month - 1] + (month == 2 && leap(y));
        auto bcd = [](unsigned v) { return static_cast<uint8_t>(v / 10 << 4 | v % 10); };
        return {static_cast<uint8_t>(days), static_cast<uint8_t>(days >> 8), bcd(hour), bcd(minute)};
    }
    const std::array<uint8_t, 4> MADE = stamp(2026, 10, 26, 12, 0); // make_card.sh's faketime

    /// A diskdef's DPB, worked out as CP/M 3's is from oodos/diskdefs.
    struct Dpb
    {
        unsigned seclen{0}, spt{0}, tracks{0}, off{0}, bls{0}, drm{0}; // drm: entries, not CP/M's entries - 1
        unsigned dsm{0}, exm{0}, dir_blocks{0};

        static Dpb from_diskdefs(const std::string &name)
        {
            Dpb p;
            std::ifstream in(EMU_OODOS_DISKDEFS);
            std::string line;
            bool on = false;
            while (std::getline(in, line))
            {
                std::istringstream words(line);
                std::string key;
                unsigned value = 0;
                words >> key;
                if (key == "diskdef")
                {
                    std::string n;
                    words >> n;
                    on = n == name;
                }
                else if (on && key == "end")
                    break;
                else if (on && words >> value)
                {
                    if (key == "seclen") p.seclen = value;
                    else if (key == "sectrk") p.spt = value;
                    else if (key == "tracks") p.tracks = value;
                    else if (key == "boottrk") p.off = value;
                    else if (key == "blocksize") p.bls = value;
                    else if (key == "maxdir") p.drm = value;
                }
            }
            if (p.bls)
            {
                p.dsm = (p.tracks - p.off) * p.spt * p.seclen / p.bls - 1;
                p.exm = p.dsm < 256 ? p.bls / 1024 - 1 : p.bls / 2048 - 1;
                p.dir_blocks = (p.drm * ENTRY + p.bls - 1) / p.bls;
            }
            return p;
        }
        unsigned pointers() const { return dsm < 256 ? 16 : 8; } ///< block pointers in an entry
        unsigned entry_records() const { return (exm + 1) * 128; }
    };

    /// The card with the OODOS image in, started up, talked to through its registers.
    struct Rig
    {
        explicit Rig(std::vector<uint8_t> bytes) : media(std::make_shared<MemoryMedia>(std::move(bytes), CARD))
        {
            card.insert(media, false);
            settle(card, [](uint8_t st) { return (st & SdCard::READY) != 0; }); // started up
        }
        Rig() : Rig(sd_image(CARD)) {}
        uint8_t reg(uint8_t r) { return card.read(r); }
        void set(uint8_t r, uint8_t v) { card.write(r, v); }
        uint8_t status() { return reg(SdCard::STATUS); }
        /// MOUNT `path` as `unit`, as software does. @return ERROR (0: mounted)
        uint8_t mount(unsigned unit, const std::string &path)
        {
            set(SdCard::UNIT, 0);
            set(SdCard::CMD, SdCard::MOUNT);
            std::vector<uint8_t> p = {static_cast<uint8_t>(unit), 0};
            p.insert(p.end(), path.begin(), path.end());
            for (size_t i = 0; i < SECTOR; ++i)
                set(SdCard::DATA, i < p.size() ? p[i] : 0);
            settle(card, settled);
            return status() & SdCard::BUSY ? 0xFF : reg(SdCard::ERROR);
        }
        /// The size of the file `name` in the directory `dir`, by LIST. @return false if it isn't there
        bool size_of(const std::string &dir, const std::string &name, uint32_t &size)
        {
            set(SdCard::UNIT, 0);
            set(SdCard::CMD, SdCard::LIST);
            for (size_t i = 0; i < SECTOR; ++i)
                set(SdCard::DATA, i < dir.size() ? static_cast<uint8_t>(dir[i]) : 0);
            settle(card, settled);
            bool found = false;
            while (status() & SdCard::DATA_READY)
            {
                uint8_t s[SECTOR];
                for (size_t i = 0; i < SECTOR; ++i)
                    s[i] = reg(SdCard::DATA);
                for (size_t e = 0; e < SECTOR; e += SdCard::LIST_ENTRY)
                {
                    const std::string n(reinterpret_cast<const char *>(s + e + 8), strnlen(reinterpret_cast<const char *>(s + e + 8), SdCard::LIST_NAME));
                    if (!found && n.size() == name.size() &&
                        std::equal(n.begin(), n.end(), name.begin(), [](char x, char y) { return std::toupper(x) == std::toupper(y); }))
                    {
                        size = unsigned{s[e]} | unsigned{s[e + 1]} << 8 | unsigned{s[e + 2]} << 16 | unsigned{s[e + 3]} << 24;
                        found = true;
                    }
                }
                settle(card, settled); // the next sector's, or the end
            }
            return found;
        }
        void transfer(uint8_t cmd, unsigned unit, uint32_t lba)
        {
            set(SdCard::UNIT, static_cast<uint8_t>(unit));
            for (unsigned i = 0; i < 4; ++i)
                set(static_cast<uint8_t>(SdCard::LBA + i), static_cast<uint8_t>(lba >> (8 * i)));
            set(SdCard::COUNT, 1);
            set(SdCard::COUNT + 1, 0);
            set(SdCard::CMD, cmd);
        }
        /// One sector of `unit` by READ. @return false if the card failed it
        bool read(unsigned unit, uint32_t lba, uint8_t *out)
        {
            transfer(SdCard::READ, unit, lba);
            settle(card, settled);
            if (!(status() & SdCard::DATA_READY))
                return false;
            for (size_t i = 0; i < SECTOR; ++i)
                out[i] = reg(SdCard::DATA);
            return status() == (SdCard::PRESENT | SdCard::READY);
        }
        /// One sector of `unit` by WRITE.
        bool write(unsigned unit, uint32_t lba, const uint8_t *in)
        {
            transfer(SdCard::WRITE, unit, lba);
            if (!(status() & SdCard::DATA_READY))
                return false;
            for (size_t i = 0; i < SECTOR; ++i)
                set(SdCard::DATA, in[i]);
            settle(card, [](uint8_t st) { return !(st & SdCard::BUSY); }); // written
            return status() == (SdCard::PRESENT | SdCard::READY);
        }

        std::shared_ptr<MemoryMedia> media;
        SdCard card;
    };

    /// An OODOS drive on a unit, by the DPB: sectors by track and sector, blocks, the directory.
    struct Drive
    {
        Rig &rig;
        unsigned unit;
        Dpb dpb;

        /// The `n`th 512-byte sector of block `b`. A unit's sectors are 512 bytes and the SD drives
        /// have no boot tracks, so it is b x (BLS / 512) + n.
        uint32_t block_lba(unsigned b, unsigned n) const
        {
            CHECK_EQ(dpb.seclen, unsigned{SECTOR});
            CHECK_EQ(dpb.off, 0u);
            return b * (dpb.bls / unsigned{SECTOR}) + n;
        }
        std::vector<uint8_t> block(unsigned b)
        {
            std::vector<uint8_t> out(dpb.bls);
            for (unsigned n = 0; n < dpb.bls / SECTOR; ++n)
                CHECK(rig.read(unit, block_lba(b, n), &out[n * SECTOR]));
            return out;
        }
        /// The whole directory: DRM entries of 32 bytes, from block 0.
        std::vector<uint8_t> directory()
        {
            std::vector<uint8_t> out;
            for (unsigned b = 0; b < dpb.dir_blocks; ++b)
            {
                std::vector<uint8_t> blk = block(b);
                out.insert(out.end(), blk.begin(), blk.end());
            }
            out.resize(size_t{dpb.drm} * ENTRY);
            return out;
        }
        unsigned pointer(const uint8_t *e, unsigned i) const
        {
            return dpb.dsm < 256 ? e[16 + i] : unsigned{e[16 + 2 * i]} | unsigned{e[17 + 2 * i]} << 8;
        }
    };

    /// The directory's free entries that aren't an SFCB's place, in order: where the next files' entries go.
    std::vector<unsigned> free_places(const std::vector<uint8_t> &dir)
    {
        std::vector<unsigned> f;
        for (unsigned i = 0; i < dir.size() / ENTRY; ++i)
            if ((i & 3) != 3 && dir[i * ENTRY] == 0xE5)
                f.push_back(i);
        return f;
    }

    /// The committed card's A: directory, as make_card.sh made it.
    std::vector<uint8_t> made_directory();

    /// A file's directory entries, in extent order: their indices in the directory.
    std::vector<unsigned> entries_of(const std::vector<uint8_t> &dir, unsigned user, const std::string &name83)
    {
        std::vector<std::pair<unsigned, unsigned>> found; // (extent, index)
        for (unsigned i = 0; i < dir.size() / ENTRY; ++i)
        {
            const uint8_t *e = &dir[i * ENTRY];
            bool same = e[0] == user;
            for (unsigned c = 0; c < 11 && same; ++c)
                same = (e[1 + c] & 0x7F) == static_cast<uint8_t>(name83[c]);
            if (same)
                found.push_back({unsigned{e[14]} * 32 + e[12], i});
        }
        std::sort(found.begin(), found.end());
        std::vector<unsigned> out;
        for (const auto &f : found)
            out.push_back(f.second);
        return out;
    }

    /// The file's records, through its entries: each covers EXM + 1 logical extents, the
    /// last holding (EX & EXM) x 128 + RC records. @return empty if an entry is out of place
    std::vector<uint8_t> records_of(Drive &d, const std::vector<uint8_t> &dir, const std::vector<unsigned> &entries)
    {
        std::vector<uint8_t> out;
        for (size_t k = 0; k < entries.size(); ++k)
        {
            const uint8_t *e = &dir[entries[k] * ENTRY];
            const unsigned extent = unsigned{e[14]} * 32 + e[12];
            CHECK_EQ(extent & ~d.dpb.exm, static_cast<unsigned>(k * (d.dpb.exm + 1))); // the k-th entry
            const unsigned records = (extent & d.dpb.exm) * 128 + e[15];
            if (k + 1 < entries.size())
                CHECK_EQ(records, d.dpb.entry_records()); // only the last is part full
            const unsigned per_block = d.dpb.bls / RECORD;
            for (unsigned b = 0; b * per_block < records; ++b)
            {
                const unsigned at = d.pointer(e, b);
                if (at < d.dpb.dir_blocks || at > d.dpb.dsm)
                    return {};
                std::vector<uint8_t> blk = d.block(at);
                const unsigned n = std::min(per_block, records - b * per_block);
                out.insert(out.end(), blk.data(), blk.data() + n * RECORD);
            }
        }
        return out;
    }

    /// The two stamps of directory entry `i`: its SFCB is entry i | 3, 10 bytes an entry from +1.
    std::pair<std::array<uint8_t, 4>, std::array<uint8_t, 4>> stamps_of(const std::vector<uint8_t> &dir, unsigned i)
    {
        const uint8_t *sfcb = &dir[(i | 3) * ENTRY];
        CHECK_EQ(sfcb[0], 0x21);
        const uint8_t *s = sfcb + 1 + (i & 3) * 10;
        return {{s[0], s[1], s[2], s[3]}, {s[4], s[5], s[6], s[7]}};
    }

    /// Every block a directory entry has is in range and nobody else's. @return the blocks in use
    std::set<unsigned> allocation(const Drive &d, const std::vector<uint8_t> &dir)
    {
        std::set<unsigned> used;
        for (unsigned b = 0; b < d.dpb.dir_blocks; ++b)
            used.insert(b);
        for (unsigned i = 0; i < dir.size() / ENTRY; ++i)
        {
            const uint8_t *e = &dir[i * ENTRY];
            if (e[0] > 15)
                continue; // free, the label, an SFCB, an XFCB
            for (unsigned p = 0; p < d.dpb.pointers(); ++p)
            {
                const unsigned b = d.pointer(e, p);
                if (!b)
                    continue;
                CHECK(b <= d.dpb.dsm);
                if (!used.insert(b).second)
                {
                    std::printf("  block %u used twice (entry %u)\n", b, i);
                    CHECK(false);
                }
            }
        }
        return used;
    }

    /// DRIVES.TXT, read as the loader will (hw/oodos.md, "Drives"): each drive's image, or the first error.
    struct Drives
    {
        struct Image
        {
            std::string path;
            bool read_only{false};
        };
        std::map<char, Image> drives; ///< 'A'-'G'
        std::string error;            ///< "line n: why"; empty if the file is good
    };
    constexpr size_t MOUNT_PATH_MAX = SECTOR - 3; ///< MOUNT's sector: the unit, the flags, the path and its NUL

    /// Parse DRIVES.TXT by its grammar: [blanks] drive ':' blanks path [blanks RO] [blanks] ['#' comment],
    /// or a blank or comment line; LF or CR LF; a UTF-8 BOM first is skipped. Anything else is an error.
    Drives parse_drives(std::string text)
    {
        Drives out;
        if (text.compare(0, 3, "\xEF\xBB\xBF") == 0)
            text.erase(0, 3);
        unsigned n = 0;
        auto bad = [&](const std::string &why) {
            out.drives.clear();
            out.error = "line " + std::to_string(n) + ": " + why;
            return out;
        };
        auto upper = [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); };
        for (size_t at = 0; at < text.size();)
        {
            ++n;
            const size_t end = std::min(text.find('\n', at), text.size());
            std::string line = text.substr(at, end - at);
            at = end + 1;
            if (end < text.size() && !line.empty() && line.back() == '\r') // CR LF; a CR at the very end is no line end
                line.pop_back();
            if (line.find('\r') != std::string::npos) // in a comment too: an editor may show it as a line end
                return bad("a CR not before LF");
            size_t i = 0;
            auto blanks = [&]() {
                const size_t from = i;
                while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
                    ++i;
                return i > from;
            };
            blanks();
            if (i == line.size() || line[i] == '#')
                continue;
            const char drive = upper(line[i]);
            if (drive < 'A' || drive > 'G' || i + 1 >= line.size() || line[i + 1] != ':')
                return bad("not a drive A-G and a colon");
            i += 2;
            if (!blanks())
                return bad("no space or tab after the colon");
            if (i == line.size() || line[i] != '/')
                return bad("the path doesn't start with /");
            const size_t from = i;
            for (; i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '#'; ++i)
                if (static_cast<unsigned char>(line[i]) < 0x20 || line[i] == 0x7F)
                    return bad("a control character in the path");
            const std::string path = line.substr(from, i - from);
            if (path.size() > MOUNT_PATH_MAX)
                return bad("the path is over " + std::to_string(MOUNT_PATH_MAX) + " bytes, more than MOUNT takes");
            for (size_t k = 1; k <= path.size();) // each name: two paths to one image otherwise
            {
                const size_t slash = std::min(path.find('/', k), path.size());
                const std::string name = path.substr(k, slash - k);
                if (name.empty() || name == "." || name == "..")
                    return bad("an empty, . or .. name in the path");
                k = slash + 1;
            }
            bool read_only = false;
            if (blanks() && i + 2 <= line.size() && upper(line[i]) == 'R' && upper(line[i + 1]) == 'O' &&
                (i + 2 == line.size() || line[i + 2] == ' ' || line[i + 2] == '\t' || line[i + 2] == '#'))
            {
                read_only = true;
                i += 2;
                blanks();
            }
            if (i < line.size() && line[i] != '#')
                return bad("\"" + line.substr(i) + "\" after the path: only RO and a comment may follow");
            if (out.drives.count(drive))
                return bad(std::string(1, drive) + ": named twice");
            for (const auto &d : out.drives)
                if (d.second.path.size() == path.size() &&
                    std::equal(path.begin(), path.end(), d.second.path.begin(), [&](char x, char y) { return upper(x) == upper(y); }))
                    return bad(path + " is drive " + std::string(1, d.first) + ": already");
            out.drives[drive] = {path, read_only};
        }
        return out;
    }

    /// The card mounted as the loader will: DRIVES.TXT's size by LIST, the file read through unit 1,
    /// then A: as unit 1.
    bool mount_a(Rig &r)
    {
        uint32_t size = 0;
        if (!r.size_of("/OODOS", "DRIVES.TXT", size) || r.mount(1, "/OODOS/DRIVES.TXT") != 0)
            return false;
        std::string text;
        uint8_t s[SECTOR];
        for (uint32_t n = 0; text.size() < size && r.read(1, n, s); ++n)
            text.append(reinterpret_cast<const char *>(s), std::min<size_t>(SECTOR, size - text.size()));
        const Drives d = parse_drives(text);
        if (!d.error.empty())
            std::printf("  DRIVES.TXT: %s\n", d.error.c_str());
        const auto a = d.drives.find('A');
        return text.size() == size && a != d.drives.end() && a->second.path == "/OODOS/A.IMG" && !a->second.read_only &&
               r.mount(1, a->second.path) == 0;
    }

    std::vector<uint8_t> made_directory()
    {
        Rig r;
        if (!mount_a(r))
        {
            CHECK(false); // the card won't mount: an empty directory, so the places checked are missing
            return {};
        }
        Drive a{r, 1, Dpb::from_diskdefs("oodos-8m")};
        return a.directory();
    }

    // ---- the OO-1's side ----------------------------------------------------

    /// The file the OO-1 writes, and what interop.sh expects of it: 0:OO1.BIN, 260 records
    /// (two entries, the first free), seed 5, made 25 October 2026 13:45 and
    /// updated 26 October 15:30: a day apart, the case cpmtools 2.23's fsck.cpm gets crosswise in an
    /// SFCB's first slot (hw/oodos.md, "Testing"), which interop.sh's fixed one passes wherever it lands.
    /// WRITEOO1.COM (oodos/sys/test/writeoo1.s) knows the same.
    const std::string NEW_NAME = "OO1     BIN";
    constexpr unsigned NEW_USER = 0, NEW_SEED = 5;
    constexpr size_t NEW_SIZE = 260 * RECORD;
    const std::array<uint8_t, 4> NEW_MADE = stamp(2026, 10, 25, 13, 45), NEW_UPDATED = stamp(2026, 10, 26, 15, 30);

    /// A stand-in for OODOS's BDOS, now only to be wrong on purpose: makes the file on a drive in
    /// CP/M 3's layout, sector by sector through the card (read, change, write back): entries in
    /// the first free slots, blocks the first free ones, both stamps in the first entry's SFCB
    /// slot and zeros in the later entries' (as the BDOS keeps them: CP/M 3 reads a file's stamps
    /// from its extent-zero entry only). `fault`: "alloc" gives it a block another file has;
    /// "stamp" puts each entry's slot in the next entry's, the first entry's update a minute
    /// later, so no slot holds what it should; "stamp-zero" does the same in an SFCB whose slots
    /// were zeros, not mkfs.cpm's $E5s.
    void stand_in_bdos(Drive &d, unsigned user, const std::string &name83, const std::vector<uint8_t> &bytes,
                       const std::array<uint8_t, 4> &made, const std::array<uint8_t, 4> &updated,
                       const std::string &fault)
    {
        std::vector<uint8_t> dir = d.directory();
        std::set<unsigned> used = allocation(d, dir);
        auto take_block = [&]() {
            if (fault == "alloc")
                return *used.lower_bound(d.dpb.dir_blocks); // README.TXT's
            unsigned b = d.dpb.dir_blocks;
            while (used.count(b))
                ++b;
            used.insert(b);
            return b;
        };
        auto change = [&](uint32_t lba, size_t offset, const uint8_t *data, size_t n) {
            uint8_t s[SECTOR];
            CHECK(d.rig.read(d.unit, lba, s));
            std::memcpy(s + offset, data, n);
            CHECK(d.rig.write(d.unit, lba, s));
        };
        // `n` bytes at `at` in the directory: an entry, or a part of one, never across sectors.
        auto put = [&](size_t at, const uint8_t *data, size_t n) {
            change(d.block_lba(static_cast<unsigned>(at / d.dpb.bls), static_cast<unsigned>(at % d.dpb.bls / SECTOR)),
                   at % SECTOR, data, n);
        };
        const bool misplace = fault == "stamp" || fault == "stamp-zero";
        auto stamps_for = [&](unsigned k) {
            std::array<uint8_t, 10> st{}; // creation, update, then the password mode and a reserved byte
            if (k != 0)
                return st;                // a later extent's: zeros
            std::memcpy(st.data(), made.data(), 4);
            std::memcpy(st.data() + 4, updated.data(), 4);
            if (misplace && k == 0)
                st[7] = static_cast<uint8_t>(st[7] + 1); // a minute later, in BCD (:30 is :31)
            return st;
        };

        const unsigned records = static_cast<unsigned>(bytes.size() / RECORD);
        const unsigned per_block = d.dpb.bls / RECORD;
        unsigned slot = 0;
        std::set<unsigned> zeroed; // the SFCBs "stamp-zero" has cleared
        for (unsigned k = 0; k * d.dpb.entry_records() < records; ++k)
        {
            while (dir[slot * ENTRY] != 0xE5 || (slot & 3) == 3) // free, and not an SFCB's place
                ++slot;
            const unsigned n = std::min(d.dpb.entry_records(), records - k * d.dpb.entry_records());
            const unsigned extent = k * (d.dpb.exm + 1) + (n - 1) / 128;
            uint8_t e[ENTRY] = {static_cast<uint8_t>(user)};
            std::memcpy(e + 1, name83.data(), 11);
            e[12] = extent & 31;
            e[14] = static_cast<uint8_t>(extent >> 5);
            e[15] = static_cast<uint8_t>(n - (n - 1) / 128 * 128);
            for (unsigned b = 0; b * per_block < n; ++b)
            {
                const unsigned at = take_block();
                if (d.dpb.dsm < 256)
                    e[16 + b] = static_cast<uint8_t>(at);
                else
                {
                    e[16 + 2 * b] = static_cast<uint8_t>(at);
                    e[17 + 2 * b] = static_cast<uint8_t>(at >> 8);
                }
                const size_t from = (size_t{k} * d.dpb.entry_records() + b * per_block) * RECORD;
                const size_t len = std::min<size_t>(d.dpb.bls, bytes.size() - from);
                for (size_t s = 0; s * SECTOR < len; ++s)
                    change(d.block_lba(at, static_cast<unsigned>(s)), 0, &bytes[from + s * SECTOR],
                           std::min(SECTOR, len - s * SECTOR));
            }
            put(size_t{slot} * ENTRY, e, ENTRY);
            dir[slot * ENTRY] = static_cast<uint8_t>(user);
            if (fault == "stamp-zero" && zeroed.insert(slot | 3).second)
            {
                const uint8_t zeros[30] = {};
                put(size_t{slot | 3} * ENTRY + 1, zeros, sizeof zeros);
            }
            const unsigned in_sfcb = misplace ? ((slot & 3) + 1) % 3 : slot & 3;
            const std::array<uint8_t, 10> st = stamps_for(k);
            put(size_t{slot | 3} * ENTRY + 1 + in_sfcb * 10, st.data(), st.size());
        }
    }

    /// The seam: the OO-1 writes 0:OO1.BIN onto A: of the card in `r`, mounted by mount_a(). OODOS
    /// itself, in a Session with a copy of the card in its slot: the monitor, C80CR, OOLDR, OODOS
    /// and its prompt, then WRITEOO1, and the card back into `r`. A fault: the stand-in, wrong.
    void write_on_the_oo1(Rig &r, const std::string &fault)
    {
        if (!fault.empty())
        {
            Drive a{r, 1, Dpb::from_diskdefs("oodos-8m")};
            stand_in_bdos(a, NEW_USER, NEW_NAME, pattern_file(NEW_SEED, NEW_SIZE), NEW_MADE, NEW_UPDATED, fault);
            return;
        }
        std::string error, out;
        std::unique_ptr<Session> s = Session::create({EMU_MACHINE_DIR "/backplane.machine", EMU_BIOS_ROM, EMU_BIOS_ROM ".lbl"}, error);
        auto card = std::make_shared<MemoryMedia>(r.media->bytes(), CARD);
        REQUIRE(s != nullptr && s->insert_sd(card, error));
        auto until = [&](const std::string &text, size_t from, int limit) {
            for (int i = 0; i < limit && out.find(text, from) == std::string::npos && !s->stopped(); ++i)
            {
                run_for(*s, frames(1));
                out += s->take_output();
            }
            const bool found = out.find(text, from) != std::string::npos;
            if (!found)
                std::printf("  never saw '%s' in '%s'\n", text.c_str(), out.substr(from).c_str());
            return found;
        };
        REQUIRE(until("\nA>", 0, 1200)); // power-on: the BIOS boots the card after the splash (AUTOBOOT)
        size_t from = out.size();
        s->send("WRITEOO1\r");
        CHECK(until("OO1.BIN WRITTEN\r\n", from, 1800));
        CHECK(until("\nA>", from, 120));
        r.media = card;
    }

    /// OODOS's CCP on the card in `r` (a copy in a Session, booted as its owner would: power on, the
    /// BIOS boots the card after the splash, OOLDR, OODOS), each of `lines` typed and run to the next prompt or question (Y/N),
    /// which the next line answers; then the card back into `r`.
    /// @return what the CCP said
    /// `ready`, if given, is called at the first prompt, before the lines (to mount a unit, say).
    std::string ccp_on_the_oo1(Rig &r, const std::vector<std::string> &lines, bool from_boot = false,
                               const std::function<void(Session &)> &ready = {})
    {
        std::string error, out;
        std::unique_ptr<Session> s = Session::create({EMU_MACHINE_DIR "/backplane.machine", EMU_BIOS_ROM, EMU_BIOS_ROM ".lbl"}, error);
        auto card = std::make_shared<MemoryMedia>(r.media->bytes(), CARD);
        if (!s || !s->insert_sd(card, error))
        {
            CHECK(false);
            return {};
        }
        auto until = [&](const std::string &text, size_t from, int limit) {
            for (int i = 0; i < limit && out.find(text, from) == std::string::npos && !s->stopped(); ++i)
            {
                run_for(*s, frames(1));
                out += s->take_output();
            }
            const bool found = out.find(text, from) != std::string::npos;
            if (!found)
                std::printf("  never saw '%s' in '%s'\n", text.c_str(), out.substr(from).c_str());
            return found;
        };
        const bool up = until("\nA>", 0, 1200); // the BIOS boots the card after the splash
        CHECK(up);
        if (!up)
            return {};
        if (ready)
            ready(*s);
        const size_t said = out.size();
        for (const std::string &line : lines)
        {
            const size_t from = out.size();
            s->send(line + "\r");
            // The line read: its echo (its first line's, as the CCP echoes what it reads; a SUBMIT running at the
            // first prompt reads its own lines first). Then to the prompt that follows it (A>, 3A>), or a question
            // (Y/N), which the next line answers.
            const std::string echo = line.substr(0, line.find('\r'));
            size_t after = std::string::npos;
            for (int i = 0; i < 1200; ++i)
            {
                if (after == std::string::npos && (after = out.find(echo, from)) != std::string::npos)
                    after += echo.size();
                if (after != std::string::npos &&
                    (out.find("A>", after) != std::string::npos || out.find("(Y/N)?", after) != std::string::npos))
                    break;
                run_for(*s, frames(1));
                out += s->take_output();
            }
            // Nothing more to wait for: the CCP prints nothing after its prompt or question, and the next line's
            // keys are each offered until the machine takes them (Session::send()).
            out += s->take_output();
        }
        r.media = card;
        return from_boot ? out : out.substr(said);
    }

    std::string env(const char *name)
    {
        const char *v = std::getenv(name);
        return v ? v : "";
    }
} // namespace

TEST(the_oo1_writes_on_an_apple_disk_and_the_card_is_saved_for_interop_sh)
{
    // Phase 6b: /DISKS/CPM.DSK (cpmtools's apple-do) mounted as unit 3 at the prompt by the card's own
    // MOUNT command, through its registers behind OODOS's back (no function 74), and C: logged in at its
    // first select; PIP copies A:'s README.TXT to C:A.TXT and PATTERN.BIN (36,864 bytes: three entries of
    // 16 KB there) to C: in user 4. Saved with OODOS_APPLE_OUT for interop.sh --apple, where
    // cpmtools reads them back and checks the disk.
    Rig r;
    auto mount_c = [](Session &s) {
        SdCard &sd = *s.sd();
        const std::string path = "/DISKS/CPM.DSK";
        sd.write(SdCard::UNIT, 0);
        sd.write(SdCard::CMD, SdCard::MOUNT);
        std::vector<uint8_t> p = {3, 0};
        p.insert(p.end(), path.begin(), path.end());
        for (size_t i = 0; i < SECTOR; ++i)
            sd.write(SdCard::DATA, i < p.size() ? p[i] : 0);
        for (int i = 0; i < 1000 && (sd.peek(SdCard::STATUS) & SdCard::BUSY); ++i) // the MOUNT done
            s.run(100);
    };
    const std::string said = ccp_on_the_oo1(r, {"pip c:a.txt=readme.txt", "pip c:[g4]=pattern.bin", "dir c:[user=4]"}, false,
                                            mount_c);
    bool clean = true;
    for (const char *w : {"INVALID", "BAD", "NOT FOUND", "ERROR", "Error", "R/O", "?\r\n"})
        if (said.find(w) != std::string::npos)
        {
            std::printf("  said '%s': '%s'\n", w, said.c_str());
            clean = false;
        }
    CHECK(clean);
    CHECK(said.find("PATTERN  BIN    36k    288") != std::string::npos);
    if (said.find("PATTERN  BIN    36k    288") == std::string::npos)
        std::printf("  said: %s\n", said.c_str());
    const std::string out = env("OODOS_APPLE_OUT");
    if (!out.empty())
    {
        std::ofstream f(out, std::ios::binary);
        f.write(reinterpret_cast<const char *>(r.media->bytes().data()),
                static_cast<std::streamsize>(r.media->bytes().size()));
        CHECK(f.good());
        std::printf("  the card saved to %s\n", out.c_str());
    }
}

TEST(the_dpb_is_oodos_8m_as_check_diskdefs_works_it_out)
{
    const Dpb p = Dpb::from_diskdefs("oodos-8m");
    CHECK_EQ(p.seclen, 512u);
    CHECK_EQ(p.spt, 16u);
    CHECK_EQ(p.off, 0u);
    CHECK_EQ(p.bls, 4096u);
    CHECK_EQ(p.dsm, 2047u);
    CHECK_EQ(p.exm, 1u);
    CHECK_EQ(p.drm, 1024u);
    CHECK_EQ(p.dir_blocks, 8u);
}

TEST(drives_txt_names_a_and_the_card_mounts_it_as_unit_1)
{
    Rig r;
    REQUIRE(r.media->sectors() == 32u * 2048);
    REQUIRE(mount_a(r));
    CHECK_EQ(r.card.unit(1).sectors, uint64_t{8 * 2048}); // all 8 MB: 1024 tracks of 16
    CHECK(!r.card.unit(1).read_only);
}

TEST(drives_txt_is_read_by_its_grammar)
{
    const Drives d = parse_drives("\xEF\xBB\xBF# the drives\r\n\r\nb: /X.IMG ro\r\n  A:\t/Y.IMG # the system\n"
                                  "\tc:  /DISKS/Long-name_1.DSK#close\n   \t\nD: /Z.IMG RO# no space\nE: /E.IMG\t");
    CHECK_EQ(d.error, std::string(""));
    CHECK_EQ(d.drives.size(), size_t{5});
    const std::pair<char, Drives::Image> want[] = {
        {'A', {"/Y.IMG", false}}, {'B', {"/X.IMG", true}}, {'C', {"/DISKS/Long-name_1.DSK", false}}, {'D', {"/Z.IMG", true}},
        {'E', {"/E.IMG", false}}};
    for (const auto &w : want)
    {
        const auto it = d.drives.find(w.first);
        REQUIRE(it != d.drives.end());
        CHECK_EQ(it->second.path, w.second.path);
        CHECK_EQ(it->second.read_only, w.second.read_only);
    }
    CHECK(parse_drives("").drives.empty() && parse_drives("").error.empty());
    CHECK_EQ(parse_drives("A: /.../..X/X..").drives.at('A').path, std::string("/.../..X/X..")); // dots, but names
    CHECK_EQ(parse_drives("A: /" + std::string(MOUNT_PATH_MAX - 1, 'P')).drives.at('A').path.size(), MOUNT_PATH_MAX);

    // Each a line the loader refuses, with its number.
    const std::pair<std::string, std::string> bad[] = {
        {"A: /C.IMG name-1.DSK\n", "line 1: \"name-1.DSK\" after the path"}, // a space in the path
        {"# ok\nA: /X.IMG RW\n", "line 2: \"RW\" after the path"},          // not a flag: RW is the default
        {"A: /X.IMG R0\n", "line 1: \"R0\" after the path"},
        {"A: /X.IMG ROM\n", "line 1: \"ROM\" after the path"},
        {"A: /X.IMG RO RO\n", "line 1: \"RO\" after the path"},
        {"A: /X.IMG\rB: /Y.IMG\n", "line 1: a CR not before LF"}, // a CR alone isn't a line end
        {"A: /X.IMG\r\r\n", "line 1: a CR not before LF"},
        {"A: /X.IMG\n# b drive\rB: /Y.IMG RO\n", "line 2: a CR not before LF"}, // not hidden in a comment
        {"A: /X.IMG # a\rb\n", "line 1: a CR not before LF"},
        {"\n\nH: /X.IMG\n", "line 3: not a drive A-G and a colon"},
        {"A /X.IMG\n", "line 1: not a drive A-G and a colon"},
        {"AB: /X.IMG\n", "line 1: not a drive A-G and a colon"},
        {"A:/X.IMG\n", "line 1: no space or tab after the colon"},
        {"A:\n", "line 1: no space or tab after the colon"},
        {"A: X.IMG\n", "line 1: the path doesn't start with /"},
        {"A: #/X.IMG\n", "line 1: the path doesn't start with /"},
        {"A: /" + std::string(MOUNT_PATH_MAX, 'P') + "\n", "line 1: the path is over 509 bytes"},
        {"A: /X.IMG\nB: /Y.IMG\na: /Z.IMG\n", "line 3: A: named twice"},
        {"A: /X.IMG\nB: /x.img RO\n", "line 2: /x.img is drive A: already"},
        {"\xEF\xBB\xBF\xEF\xBB\xBF" "A: /X.IMG\n", "line 1: not a drive A-G and a colon"}, // one BOM only
        {"A: /X.IMG\nB: /Y.IMG\r", "line 2: a CR not before LF"}, // at the very end, with no LF
        {"A: /X.IMG\r", "line 1: a CR not before LF"},
        {"A: /D//X.IMG\n", "line 1: an empty, . or .. name in the path"},
        {"A: /D/./X.IMG RO\n", "line 1: an empty, . or .. name in the path"},
        {"A: /D/../X.IMG\n", "line 1: an empty, . or .. name in the path"},
        {"A: /D/\n", "line 1: an empty, . or .. name in the path"},
        {"A: /\n", "line 1: an empty, . or .. name in the path"},
    };
    for (const auto &b : bad)
    {
        const Drives e = parse_drives(b.first);
        std::printf("  %s\n", e.error.c_str());
        CHECK(e.error.compare(0, b.second.size(), b.second) == 0);
        CHECK(e.drives.empty());
    }
}

TEST(the_label_and_an_sfcb_every_fourth_entry_are_where_cpmtools_put_them)
{
    Rig r;
    REQUIRE(mount_a(r));
    Drive a{r, 1, Dpb::from_diskdefs("oodos-8m")};
    // The directory's first sector is the unit's first: no boot tracks.
    uint8_t s[SECTOR];
    REQUIRE(r.read(1, a.block_lba(0, 0), s));
    CHECK_EQ(s[0], 0x20);
    CHECK_EQ(std::string(reinterpret_cast<const char *>(s + 1), 11), std::string("OODOS      "));
    CHECK_EQ(s[12], 0x31); // creation and update stamps
    const std::vector<uint8_t> dir = a.directory();
    REQUIRE(dir.size() == 1024u * ENTRY);
    unsigned sfcbs = 0, files = 0, other = 0;
    for (unsigned i = 1; i < 1024; ++i)
    {
        const uint8_t st = dir[i * ENTRY];
        if ((i & 3) == 3)
            sfcbs += st == 0x21;
        else if (st <= 15)
            ++files;
        else if (st != 0xE5)
            ++other;
    }
    CHECK_EQ(sfcbs, 256u);
    CHECK(files > 0);
    CHECK_EQ(other, 0u); // the label in entry 0, then files' entries and free ones: no XFCB, nothing else
    // The label's own stamps, in its bytes 24-31: made at make_card.sh's moment.
    CHECK(std::equal(MADE.begin(), MADE.end(), dir.begin() + 24));
    allocation(a, dir);
}

TEST(each_file_is_where_its_entries_say_with_its_stamps)
{
    Rig r;
    REQUIRE(mount_a(r));
    Drive a{r, 1, Dpb::from_diskdefs("oodos-8m")};
    const std::vector<uint8_t> dir = a.directory();
    struct File
    {
        unsigned user;
        std::string name;
        std::vector<uint8_t> bytes;
        size_t entries;
    };
    const File files[] = {
        {0, "README  TXT",
         text_file({"THIS IS AN OODOS DRIVE, MADE ON LINUX BY CPMTOOLS.",
                    "OODOS READS IT AS DRIVE A:, SD UNIT 1, /OODOS/A.IMG ON THE CARD."}),
         1},
        {0, "PATTERN BIN", pattern_file(1, 36864), 2}, // 288 records: 256 in one entry, 32 in the next
        {3, "USER3   TXT", text_file({"A FILE IN USER 3."}), 1},
        {3, "SMALL   BIN", pattern_file(3, 384), 1},
    };
    for (const File &f : files)
    {
        std::printf("  %u:%s\n", f.user, f.name.c_str());
        const std::vector<unsigned> e = entries_of(dir, f.user, f.name);
        CHECK_EQ(e.size(), f.entries);
        if (e.empty())
            continue;
        CHECK(records_of(a, dir, e) == f.bytes);
        for (unsigned i : e) // cpmtools stamps every entry of a file, not just the first
        {
            const auto st = stamps_of(dir, i);
            CHECK(st.first == MADE);
            CHECK(st.second == MADE);
        }
    }
    CHECK(entries_of(dir, 3, "README  TXT").empty()); // users are apart
}

TEST(the_oo1_writes_a_file_and_the_card_is_saved_for_interop_sh)
{
    Rig r;
    REQUIRE(mount_a(r));
    const std::vector<uint8_t> before = r.media->bytes();
    write_on_the_oo1(r, env("OODOS_CARD_FAULT"));
    const std::string out = env("OODOS_CARD_OUT");
    if (!out.empty())
    {
        std::ofstream f(out, std::ios::binary);
        f.write(reinterpret_cast<const char *>(r.media->bytes().data()),
                static_cast<std::streamsize>(r.media->bytes().size()));
        CHECK(f.good());
        std::printf("  the card saved to %s\n", out.c_str());
    }

    // Read back from a fresh card, mounted again, as cpmtools will.
    Rig again(r.media->bytes());
    REQUIRE(mount_a(again));
    Drive a{again, 1, Dpb::from_diskdefs("oodos-8m")};
    const std::vector<uint8_t> dir = a.directory();
    allocation(a, dir);
    const std::vector<unsigned> e = entries_of(dir, NEW_USER, NEW_NAME), places = free_places(made_directory());
    REQUIRE(e.size() == 2u);
    REQUIRE(places.size() >= 2u);
    CHECK_EQ(e[0], places[0]); // the first free entries that aren't an SFCB's place, as the BDOS takes them
    CHECK_EQ(e[1], places[1]);
    CHECK(records_of(a, dir, e) == pattern_file(NEW_SEED, NEW_SIZE));
    // The stamps in the extent-zero entry's slot only (CP/M 3 reads them there); the later entry's 0.
    const auto st = stamps_of(dir, e[0]), later = stamps_of(dir, e[1]);
    CHECK(st.first == NEW_MADE);
    CHECK(st.second == NEW_UPDATED);
    const std::array<uint8_t, 4> zero{};
    CHECK(later.first == zero);
    CHECK(later.second == zero);
    CHECK(records_of(a, dir, entries_of(dir, 0, "PATTERN BIN")) == pattern_file(1, 36864));
    // Nothing else changed: the directory's sectors that hold its two entries and their SFCBs (16
    // entries a sector), and 65 of records (a block's sectors the file doesn't reach are zeroed, as
    // they were).
    const std::set<unsigned> dirsecs = {e[0] / 16, e[1] / 16, (e[0] | 3) / 16, (e[1] | 3) / 16};
    size_t sectors = 0;
    for (size_t n = 0; n < before.size() / SECTOR; ++n)
        sectors += std::memcmp(before.data() + n * SECTOR, r.media->bytes().data() + n * SECTOR, SECTOR) != 0;
    CHECK_EQ(sectors, dirsecs.size() + 65);
}

TEST(the_ccp_erases_and_renames_on_a_and_the_card_is_saved_for_interop_sh)
{
    // Phase 4a's ERA and REN, by the CCP on the committed card: what they leave on A.IMG checked
    // here and, with OODOS_CCP_OUT, by interop.sh --ccp with cpmtools (fsck.cpm, cpmls -F, cpmcp).
    Rig r;
    REQUIRE(mount_a(r));
    const std::string said = ccp_on_the_oo1(r, {"ren readme.doc=readme.txt", "ren pattern.dat=pattern.bin",
                                                "user 3", "era small.bin", "user 0", "era *.prl", "y"});
    CHECK(said.find("ERASE *.PRL (Y/N)?") != std::string::npos);
    CHECK(said.find("No File") == std::string::npos);
    CHECK(said.find("?\r\n") == std::string::npos); // no command refused
    const std::string out = env("OODOS_CCP_OUT");
    if (!out.empty())
    {
        std::ofstream f(out, std::ios::binary);
        f.write(reinterpret_cast<const char *>(r.media->bytes().data()),
                static_cast<std::streamsize>(r.media->bytes().size()));
        CHECK(f.good());
        std::printf("  the card saved to %s\n", out.c_str());
    }
    Rig again(r.media->bytes());
    REQUIRE(mount_a(again));
    Drive a{again, 1, Dpb::from_diskdefs("oodos-8m")};
    const std::vector<uint8_t> dir = a.directory();
    allocation(a, dir);
    CHECK(entries_of(dir, 0, "README  TXT").empty());
    CHECK(entries_of(dir, 0, "PATTERN BIN").empty());
    CHECK(entries_of(dir, 3, "SMALL   BIN").empty());
    CHECK(entries_of(dir, 0, "HELLO   PRL").empty());
    CHECK(records_of(a, dir, entries_of(dir, 0, "README  DOC")) ==
          text_file({"THIS IS AN OODOS DRIVE, MADE ON LINUX BY CPMTOOLS.",
                     "OODOS READS IT AS DRIVE A:, SD UNIT 1, /OODOS/A.IMG ON THE CARD."}));
    const std::vector<unsigned> pat = entries_of(dir, 0, "PATTERN DAT");
    CHECK_EQ(pat.size(), size_t{2}); // both entries renamed
    CHECK(records_of(a, dir, pat) == pattern_file(1, 36864));
    CHECK(records_of(a, dir, entries_of(dir, 3, "USER3   TXT")) == text_file({"A FILE IN USER 3."}));
    CHECK(!entries_of(dir, 0, "HELLO   COM").empty());
}

TEST(pip_on_a_copies_joins_and_changes_files_and_the_card_is_saved_for_interop_sh)
{
    // Phase 4b2's PIP, from the card's A:, on A: itself: a copy, a drive's copy into user 5 (PATTERN.BIN,
    // two entries), two files joined (README.TXT and 3:USER3.TXT), one by characters ([L]); checked here
    // and, with OODOS_PIP_OUT, by interop.sh --pip with cpmtools.
    Rig r;
    REQUIRE(mount_a(r));
    const std::string said = ccp_on_the_oo1(r, {"pip copy.txt=readme.txt", "pip a:[g5]=pattern.bin",
                                                "pip joined.txt=readme.txt,user3.txt[g3]",
                                                "pip lower.txt=readme.txt[l]"});
    bool clean = true;
    for (const char *w : {"INVALID", "BAD", "NOT FOUND", "ERROR", "Error", "R/O", "?\r\n"})
        if (said.find(w) != std::string::npos)
        {
            std::printf("  said '%s': '%s'\n", w, said.c_str());
            clean = false;
        }
    CHECK(clean);
    const std::string out = env("OODOS_PIP_OUT");
    if (!out.empty())
    {
        std::ofstream f(out, std::ios::binary);
        f.write(reinterpret_cast<const char *>(r.media->bytes().data()),
                static_cast<std::streamsize>(r.media->bytes().size()));
        CHECK(f.good());
        std::printf("  the card saved to %s\n", out.c_str());
    }
    Rig again(r.media->bytes());
    REQUIRE(mount_a(again));
    Drive a{again, 1, Dpb::from_diskdefs("oodos-8m")};
    const std::vector<uint8_t> dir = a.directory();
    allocation(a, dir);
    const std::string l1 = "THIS IS AN OODOS DRIVE, MADE ON LINUX BY CPMTOOLS.",
                      l2 = "OODOS READS IT AS DRIVE A:, SD UNIT 1, /OODOS/A.IMG ON THE CARD.";
    CHECK(records_of(a, dir, entries_of(dir, 0, "COPY    TXT")) == text_file({l1, l2}));
    const std::vector<unsigned> pat = entries_of(dir, 5, "PATTERN BIN");
    CHECK_EQ(pat.size(), size_t{2});
    CHECK(records_of(a, dir, pat) == pattern_file(1, 36864));
    CHECK(records_of(a, dir, entries_of(dir, 0, "JOINED  TXT")) == text_file({l1, l2, "A FILE IN USER 3."}));
    std::string low1 = l1, low2 = l2;
    for (char &c : low1)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (char &c : low2)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    CHECK(records_of(a, dir, entries_of(dir, 0, "LOWER   TXT")) == text_file({low1, low2}));
    for (const char *t : {"COPY    $$$", "JOINED  $$$", "LOWER   $$$"})
        CHECK(entries_of(dir, 0, t).empty());
    CHECK(entries_of(dir, 5, "PATTERN $$$").empty());
}

TEST(gencom_and_put_on_a_and_the_card_is_saved_for_interop_sh)
{
    // Phase 5b, from the card's A:, on A: itself: PIP copies HELLO.COM (SYS: [R]) to H2.COM, GENCOM gives H2.COM two SCB
    // entries, PUT sends TYPE README.TXT's output to PUTOUT.TXT; checked here and, with OODOS_RSX_OUT, by
    // interop.sh --rsx with cpmtools (H2.COM against gencom.py's, PUTOUT.TXT's text, no NAME.$$$ left).
    Rig r;
    REQUIRE(mount_a(r));
    const std::string said = ccp_on_the_oo1(r, {"pip h2.com=hello.com[r]", "gencom h2 [scb=(34,02),(06,5a)]",
                                                "put console output to file putout.txt", "type readme.txt",
                                                "hello"});
    bool clean = true;
    for (const char *w : {"Invalid", "INVALID", "No File", "ERROR", "Error", "Read only", "Insufficient", "?\r\n"})
        if (said.find(w) != std::string::npos)
        {
            std::printf("  said '%s': '%s'\n", w, said.c_str());
            clean = false;
        }
    CHECK(clean);
    CHECK(said.find("Putting console output to file: PUTOUT.TXT") != std::string::npos);
    const std::string out = env("OODOS_RSX_OUT");
    if (!out.empty())
    {
        std::ofstream f(out, std::ios::binary);
        f.write(reinterpret_cast<const char *>(r.media->bytes().data()),
                static_cast<std::streamsize>(r.media->bytes().size()));
        CHECK(f.good());
        std::printf("  the card saved to %s\n", out.c_str());
    }
    Rig again(r.media->bytes());
    REQUIRE(mount_a(again));
    Drive a{again, 1, Dpb::from_diskdefs("oodos-8m")};
    const std::vector<uint8_t> dir = a.directory();
    allocation(a, dir);
    const std::string l1 = "THIS IS AN OODOS DRIVE, MADE ON LINUX BY CPMTOOLS.",
                      l2 = "OODOS READS IT AS DRIVE A:, SD UNIT 1, /OODOS/A.IMG ON THE CARD.";
    const std::vector<uint8_t> put = records_of(a, dir, entries_of(dir, 0, "PUTOUT  TXT"));
    const std::string want = "\n" + l1 + "\r\n" + l2 + "\r\n";
    CHECK(put.size() >= want.size() && std::string(put.begin(), put.begin() + static_cast<long>(want.size())) == want);
    const std::vector<uint8_t> h2 = records_of(a, dir, entries_of(dir, 0, "H2      COM"));
    REQUIRE(h2.size() >= 16);
    const size_t t = static_cast<size_t>(h2[14] | h2[15] << 8) * 128; // the attached table: two SCB entries
    CHECK(h2[12] == 2 && h2.size() == t + 128 && h2[t] == 0x34 && h2[t + 1] == 0x02 && h2[t + 2] == 2 &&
          h2[t + 16] == 0x06 && h2[t + 17] == 0x5A && h2[t + 18] == 2);
    for (const char *tmp : {"PUTOUT  $$$", "H2      $$$"})
        CHECK(entries_of(dir, 0, tmp).empty());
}

TEST(profile_sub_runs_at_the_first_prompt_and_the_card_is_saved_for_interop_sh)
{
    // Phase 5c: PIP makes A:PROFILE.SUB from the console; the card booted again runs it at the first prompt
    // (SUBMIT PROFILE, shown as typed), its temporary file gone after; saved with OODOS_SUBMIT_OUT for
    // interop.sh --submit. Without SUBMIT.COM, the boot says SUBMIT? and goes on.
    Rig r;
    REQUIRE(mount_a(r));
    std::string said = ccp_on_the_oo1(r, {"pip profile.sub=con:\rtype readme.txt\r\x1a"});
    CHECK(said.find("ERROR") == std::string::npos && said.find("INVALID") == std::string::npos);
    said = ccp_on_the_oo1(r, {"dir"}, true);
    const size_t first = said.find("\nA>");
    CHECK(first != std::string::npos && said.compare(first + 3, 14, "SUBMIT PROFILE") == 0);
    CHECK(said.find("A>type readme.txt\r\nTHIS IS AN OODOS DRIVE") != std::string::npos);
    if (said.find("A>type readme.txt") == std::string::npos)
        std::printf("  said '%s'\n", said.c_str());
    const std::string out = env("OODOS_SUBMIT_OUT");
    if (!out.empty())
    {
        std::ofstream f(out, std::ios::binary);
        f.write(reinterpret_cast<const char *>(r.media->bytes().data()),
                static_cast<std::streamsize>(r.media->bytes().size()));
        CHECK(f.good());
        std::printf("  the card saved to %s\n", out.c_str());
    }
    {
        Rig again(r.media->bytes());
        REQUIRE(mount_a(again));
        Drive a{again, 1, Dpb::from_diskdefs("oodos-8m")};
        const std::vector<uint8_t> dir = a.directory();
        CHECK(!entries_of(dir, 0, "PROFILE SUB").empty());
        for (const char *t : {"SUB00   $$$", "SUB01   $$$"})
            CHECK(entries_of(dir, 0, t).empty());
    }
    // On a fresh card: SUBMIT.COM erased first (no PROFILE.SUB yet, so nothing runs at that boot), then
    // the profile made; its boot says SUBMIT? and goes on.
    Rig bare;
    REQUIRE(mount_a(bare));
    ccp_on_the_oo1(bare, {"era submit.com", "pip profile.sub=con:\rtype readme.txt\r\x1a"});
    said = ccp_on_the_oo1(bare, {"dir"}, true);
    CHECK(said.find("A>SUBMIT PROFILE\r\nSUBMIT?\r\nA>") != std::string::npos);
    if (said.find("A>SUBMIT PROFILE\r\nSUBMIT?\r\nA>") == std::string::npos)
        std::printf("  said '%s'\n", said.c_str());
}

TEST(the_utilities_erase_rename_set_and_initdir_on_a_and_the_card_is_saved_for_interop_sh)
{
    // Phase 4b1's ERASE, RENAME, SET and INITDIR, from the card's A: (make_card.sh put them there),
    // on A: itself: what they leave checked here and, with OODOS_UTILS_OUT, by interop.sh --utils
    // with cpmtools. INITDIR recovers A:'s SFCBs, SET gives two files XFCBs in the free SFCB places
    // (3 and 7, the first free), then INITDIR makes the SFCBs again, moving those two out first.
    Rig r;
    REQUIRE(mount_a(r));
    const std::string said = ccp_on_the_oo1(r, {"era *.prl [confirm]", "y",
                                                "ren *.dat=*.bin",
                                                "set readme.txt [ro, archive=on, f1=on]",
                                                "set writeoo1.com [sys]",
                                                "initdir a:", "y",
                                                "set [protect=on]",
                                                "set pattern.dat [password=secret, protect=write]",
                                                "set testsys.sys [password=other, protect=delete]",
                                                "initdir a:", "y",
                                                "set [create=on, update=on]",
                                                "set [name=oodos.4b1]"});
    const char *want[] = {"ERASE A:HELLO.PRL (Y/N)? ",
                          "\nPATTERN.DAT=PATTERN.BIN\r",
                          "\nA:README.TXT set to Read Only (RO), Archive=ON, F1=ON\r",
                          "\nA:WRITEOO1.COM set to System (SYS)\r",
                          "\nDirectory already re-formatted.\r\nDo you wish to recover date/time directory space (Y/N)? ",
                          "\nA: Password Protection = ON\r",
                          "\nA:PATTERN.DAT Protection = Write\r",
                          "\nA:TESTSYS.SYS Protection = Delete\r",
                          ("\nINITDIR WILL ACTIVATE TIME STAMPS FOR SPECIFIED DRIVE.\r\n"
                           "Do you really want to re-format the directory: A (Y/N)? "),
                          "\nA: Create = ON\r\nA: Update = ON\r",
                          "\nA: Label = OODOS.4B1\r"};
    bool all = true;
    for (const char *w : want)
        if (said.find(w) == std::string::npos)
        {
            std::printf("  not said: '%s'\n", w);
            all = false;
        }
    for (const char *w : {"?\r\n", "Error", "Invalid", "not found", "Wrong", "Password:", "Password Error", "Not ", "No File"})
        if (said.find(w) != std::string::npos)
        {
            std::printf("  said '%s'\n", w); // a command refused, or a message not asked for
            all = false;
        }
    if (!all)
        std::printf("  said: '%s'\n", said.c_str());
    CHECK(all);
    const std::string out = env("OODOS_UTILS_OUT");
    if (!out.empty())
    {
        std::ofstream f(out, std::ios::binary);
        f.write(reinterpret_cast<const char *>(r.media->bytes().data()),
                static_cast<std::streamsize>(r.media->bytes().size()));
        CHECK(f.good());
        std::printf("  the card saved to %s\n", out.c_str());
    }
    Rig again(r.media->bytes());
    REQUIRE(mount_a(again));
    Drive a{again, 1, Dpb::from_diskdefs("oodos-8m")};
    const std::vector<uint8_t> dir = a.directory();
    allocation(a, dir);
    // The label: its new name, passwords enforced, creation and update stamps (0x80 | 0x31)
    CHECK_EQ(std::string(reinterpret_cast<const char *>(&dir[1]), 11), std::string("OODOS   4B1"));
    CHECK_EQ(unsigned{dir[12]}, 0xB1u);
    unsigned sfcbs = 0;
    for (unsigned i = 3; i < 1024; i += 4)
        sfcbs += dir[i * ENTRY] == 0x21;
    CHECK_EQ(sfcbs, 256u); // made again
    CHECK(entries_of(dir, 0, "HELLO   PRL").empty());
    CHECK(entries_of(dir, 0, "PATTERN BIN").empty());
    const std::vector<unsigned> pat = entries_of(dir, 0, "PATTERN DAT");
    CHECK_EQ(pat.size(), size_t{2});
    CHECK(records_of(a, dir, pat) == pattern_file(1, 36864));
    const std::vector<unsigned> readme = entries_of(dir, 0, "README  TXT");
    REQUIRE(readme.size() == 1u);
    const uint8_t *e = &dir[readme[0] * ENTRY];
    CHECK((e[1] & 0x80) && (e[9] & 0x80) && (e[11] & 0x80) && !(e[10] & 0x80)); // F1, RO, archived; not SYS
    const std::vector<unsigned> w1 = entries_of(dir, 0, "WRITEOO1COM");
    REQUIRE(w1.size() == 1u);
    CHECK(dir[w1[0] * ENTRY + 10] & 0x80);
    // The XFCBs (16 + the user), moved out of the SFCBs' places, the modes in them and in the
    // files' SFCB slots (bit 7 Read, 6 Write, 5 Delete); every stamp 0, as INITDIR makes them.
    const std::vector<unsigned> xp = entries_of(dir, 16, "PATTERN DAT"), xt = entries_of(dir, 16, "TESTSYS SYS");
    REQUIRE(xp.size() == 1u);
    REQUIRE(xt.size() == 1u);
    const std::vector<uint8_t> made = made_directory();
    const std::vector<unsigned> prl = entries_of(made, 0, "HELLO   PRL"), places = free_places(made);
    REQUIRE(prl.size() == 1u);
    REQUIRE(!places.empty());
    CHECK_EQ(xp[0], prl[0]);    // HELLO.PRL's, erased: the lowest free entry not an SFCB's place
    CHECK_EQ(xt[0], places[0]); // the next: the first the card had free
    CHECK_EQ(dir[xp[0] * ENTRY + 12] & 0xE0, 0x40);
    CHECK_EQ(dir[xt[0] * ENTRY + 12] & 0xE0, 0x20);
    auto mode = [&](unsigned i) { return dir[(i | 3) * ENTRY + 1 + (i & 3) * 10 + 8]; };
    CHECK_EQ(mode(pat[0]) & 0xE0, 0x40);
    CHECK_EQ(mode(entries_of(dir, 0, "TESTSYS SYS").at(0)) & 0xE0, 0x20);
    const std::array<uint8_t, 4> zero{};
    CHECK(stamps_of(dir, pat[0]).first == zero && stamps_of(dir, pat[0]).second == zero);
    CHECK(records_of(a, dir, readme) ==
          text_file({"THIS IS AN OODOS DRIVE, MADE ON LINUX BY CPMTOOLS.",
                     "OODOS READS IT AS DRIVE A:, SD UNIT 1, /OODOS/A.IMG ON THE CARD."}));
    CHECK(records_of(a, dir, entries_of(dir, 3, "SMALL   BIN")) == pattern_file(3, 384));
}

int main()
{
    return run_all();
}
