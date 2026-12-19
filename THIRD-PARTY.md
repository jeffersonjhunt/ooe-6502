# Third-party material

Everything not listed here is the project's own, under [LICENSE](LICENSE) (MIT). The One Off Endeavors logo and the
OOCS livery are not third party but are all rights reserved ([TRADEMARKS.md](TRADEMARKS.md)).

| What | From | Licence | Folder |
|---|---|---|---|
| The 6502 CPU core, originally derived from mos6502 | [gianlucag/mos6502](https://github.com/gianlucag/mos6502), Gianluca Ghettini | MIT ([mos6502_LICENSE](licenses/mos6502_LICENSE)) | [`components/cpu6502/`](components/cpu6502/) |
| minimp3, the sound card's MP3 decoder, unchanged | [lieff/minimp3](https://github.com/lieff/minimp3) `ea99364` | CC0 1.0 ([minimp3_LICENSE](licenses/minimp3_LICENSE)) | [`third_party/minimp3/`](third_party/minimp3/) |
| The OO-AP's MBF arithmetic, derived from the single-precision routines of MATH1.ASM and MATH2.ASM; its FTOA and ATOF in MBF mode, from STR$, VAL and the double routines they use (MATH1.ASM, MATH2.ASM, BISTRS.ASM) | Microsoft GW-BASIC (1983), <https://github.com/microsoft/GW-BASIC> | MIT, Microsoft's notice ([gwbasic_LICENSE](licenses/gwbasic_LICENSE)) | [`components/devices/ooap_math.cpp`](components/devices/ooap_math.cpp), [`components/devices/ooap_text.cpp`](components/devices/ooap_text.cpp) |
| IBM VGA 8x16, the text font inside the kits' `bios.rom` | The Ultimate Oldschool PC Font Pack v2.2 by VileR (<https://int10h.org/oldschool-pc-fonts/>), by way of oo-1 and oo-2 | CC BY-SA 4.0 (`LICENSE-CC-BY-SA-4.0.txt` in each kit) | [`oo1/1.0/`](oo1/1.0/), [`oo2/`](oo2/) (each version) |
| GW-BASIC on the OO-1's demo card (`GWBASIC.COM`, `GWBASIC.OVL`), built from oodos 1.0.1 | Microsoft GW-BASIC (1983), translated to the 65C02 | MIT, Microsoft's notice ([LICENSE-gwbasic.txt](oo1/1.0/LICENSE-gwbasic.txt), and `LICENSE.TXT` on the card) | [`test/host/sd/`](test/host/sd/) (`demo.sparse`), its licence in [`oo1/1.0/`](oo1/1.0/) |

The third-party licences, but for the kits', are in [licenses/](licenses/).
