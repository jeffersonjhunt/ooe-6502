# Release tools

Used when the emulator goes to the site (the records: the site's deploy notes).

- The catalog's cards are built where their software is: OODOS's cards by the oodos repository's
  `tools/make_card.sh`, the OO-Amp card (`make_ooamp_card.sh`, its README section) by OO-Amp's own
  repository, with its seed folder.
- `romscan.py LIST ROOT` looks for any 64-byte run of a protected file in a site build before it
  is deployed; it prints the matches' names and counts, nothing from the files themselves. A path
  in LIST under `fixtures/ooamp-card/` is left out and counted (the owner's seed for the OO-Amp
  card, 2026-11-28); every other fixtures folder stays protected.
- `mac-romscan.sh APP DWARF FIXTURES` is the same scan for the Mac app's download (docs/mac-release.md): over the
  app, against the site scan's fixtures folders, with the OO-2 kit's `bios.rom` as the control under a name of its
  own. It runs `romscan.py --offsets` (each match's place; the site's use, without the flag, is unchanged) and
  passes only with the control found and every match inside a region the owner accepted
  (`mac-romscan-exempt.txt`, placed by `mac_regions.py` from the archive's dSYM). It prints counts only.
