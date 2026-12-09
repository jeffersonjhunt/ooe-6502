# Release tools

Used when the emulator goes to the site (the records: the site's deploy notes).

- The catalog's cards are built where their software is: OODOS's cards by the oodos repository's
  `tools/make_card.sh`, the OO-Amp card (`make_ooamp_card.sh`, its README section) by OO-Amp's own
  repository, with its seed folder.
- `romscan.py LIST ROOT` looks for any 64-byte run of a protected file in a build; it prints the
  matches' names and counts, nothing from the files themselves. A path in LIST under
  `fixtures/ooamp-card/` is left out and counted (the owner's seed for the OO-Amp card,
  2026-11-28); every other fixtures folder stays protected.
- `web-romscan.sh BUILD FIXTURES CONTROL` is the web pages' scan, which every page build runs as its last step
  (`apps/web/ui/vite.config.ts`), so the site only ever copies a scanned build. Over the build, against `apple2e`,
  `disks`, `SIDs` and `rom_images`, with the kit ROM the page's core embeds as the control, which must be found. It
  runs `romscan.py --accept web-romscan-accepted.txt`: a match wholly inside a byte run the owner accepted (three
  standard tables both cores hold: the Disk II's 6-and-2 table, the C library's digit values and month names) isn't
  one; any other match fails the build, and so do missing fixtures (exit 2). It prints counts and the matching build
  files' names only. `OOE_ROMSCAN=off` skips it, for a build that isn't to be published.
- `mac-romscan.sh APP DWARF FIXTURES` is the same scan for the Mac app's download (docs/mac-release.md): over the
  app, against the web scan's fixtures folders, with the OO-2 kit's `bios.rom` as the control under a name of its
  own. It runs `romscan.py --offsets` (each match's place; the site's use, without the flag, is unchanged) and
  passes only with the control found and every match inside a region the owner accepted
  (`mac-romscan-exempt.txt`, placed by `mac_regions.py` from the archive's dSYM). It prints counts only.
