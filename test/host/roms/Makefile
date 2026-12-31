# The emulator's test ROMs: our own small programs for the Apple-1 and Eater machines, and the OO-2 proof
# machine's 65816 ROM (oo2proof.s, its own layout oo2proof.cfg: eleven 64 KB flash pages), assembled with
# oocc's own ca65 and ld65, at the commit in tools/oocc.pin, which tools/oocc.sh fetches, builds once per pin into
# the cache and names (ooe-6502 issue 145); no stock cc65 is used. OOCC, the folder oocc.sh printed, skips asking
# it again. The built images are committed with their sums (MANIFEST, held by tools/check_kit.py), so the suites
# need no assembler; this Makefile is for changing a source. The proof ROM's pages 9-10 are the boot sound's
# object, made here by tools/mkbootsound.py (python3) as bootsound.bin, not committed.
#
#   make             assemble every ROM here (then update MANIFEST: sha256sum *.rom *.lbl)
#   make check       assemble into a scratch folder and compare with the committed images

PYTHON ?= python3
OUT  ?= .
TOOLS = ../../../tools
ifeq ($(filter clean,$(MAKECMDGOALS)),)
ifeq ($(origin OOCC),undefined)
OOCC := $(shell $(TOOLS)/oocc.sh)
endif
ifeq ($(wildcard $(OOCC)/.built),)
$(error no oocc at '$(OOCC)' (tools/oocc.sh))
endif
endif
CA65 = $(OOCC)/bin/ca65
LD65 = $(OOCC)/bin/ld65

ROMS = a1mon.rom sermon.rom lcd8.rom lcd4.rom kbd.rom blink.rom oo2proof.rom
OBJS = $(ROMS:.rom=.o)
# The label files ld65 writes beside two of them: the monitor's, and the OO-2 proof ROM's (the Mac app's debugger)
LBLS = a1mon.lbl oo2proof.lbl

all: $(addprefix $(OUT)/,$(ROMS))

# name, sources (the first assembled), ca65 flags, and the layout (rom.cfg unless given)
define rom
$(OUT)/$(1).o: $(2) $(or $(4),rom.cfg)
	$(CA65) -g $(3) -o $$@ $$<
$(OUT)/$(1).rom: $(OUT)/$(1).o $(or $(4),rom.cfg)
	$(LD65) -C $(or $(4),rom.cfg) -o $$@ $(if $(filter a1mon oo2proof,$(1)),-Ln $(OUT)/$(1).lbl) $$<
endef

$(eval $(call rom,a1mon,mon.s,))
$(eval $(call rom,sermon,mon.s,-D ACIA))
$(eval $(call rom,lcd8,hello.s lcd.inc,-D LCD8))
$(eval $(call rom,lcd4,hello.s lcd.inc,))
$(eval $(call rom,kbd,kbd.s lcd.inc,))
$(eval $(call rom,blink,blink.s,))
$(eval $(call rom,oo2proof,oo2proof.s $(OUT)/bootsound.bin,--bin-include-dir $(OUT),oo2proof.cfg))

$(OUT)/bootsound.bin: $(TOOLS)/mkbootsound.py $(TOOLS)/sndflash/wave.bin $(TOOLS)/sndflash/doctables.inc
	$(PYTHON) -I $(TOOLS)/mkbootsound.py $@

check:
	@tmp=$$(mktemp -d) && $(MAKE) --no-print-directory -s OUT=$$tmp OOCC=$(OOCC) all && \
	  bad=0; for f in $(ROMS) $(LBLS); do cmp -s $$tmp/$$f $$f || { echo "$$f: differs from its source"; bad=1; }; done; \
	  for f in $(ROMS) $(OBJS) $(LBLS) bootsound.bin; do rm -f "$$tmp/$$f"; done; rmdir "$$tmp"; \
	  [ $$bad = 0 ] && echo "test ROMs: all $(words $(ROMS)) match their sources"

clean:
	rm -f $(OBJS) bootsound.bin

.PHONY: all check clean
