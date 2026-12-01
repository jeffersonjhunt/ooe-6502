# Release tools

Used when the emulator goes to the site and when a card goes into the disk catalog
(the records: hw/oodos.md and the site's deploy notes).

- The GW-BASIC catalog card and its tools (`make_gwbasic_card.sh`, `gwbasic-readme-section.txt`) are
  retired at OODOS 1.0: the demo card holds GW-BASIC, its licence and `basic/`'s programs
  (`oodos/tools/make_card.sh`), and the catalog's 1.0 card is a copy of it.
- `make_ooamp_card.sh SEED OOAMP OUT.img.gz` builds the OO-Amp card for the catalog: OO-Amp's
  test card (`make testcard MEDIA_DIR=`, OO-Amp's feat/media-dir) built against this checkout, with
  the owner's seed folder (`emulator/test/host/fixtures/ooamp-card`): its SIDs on C:, its MP3s on D:,
  F: and G: (`oodos-32m`, as many as they need), its WAVs on E:, under unique 8.3 names; a playlist
  for each kind and `C:ALL.M3U`; and README.TXT on A: with `ooamp-readme-section.txt` and the name
  map. Needs Docker and `hostpath` (or HOST_WORKSPACE); works in `build/ooamp-card/`.
- `ooamp-readme-section.txt` is the OO-Amp card README's section, before the name map.
- `romscan.py LIST ROOT` looks for any 64-byte run of a protected file in a site build before it
  is deployed; it prints the matches' names and counts, nothing from the files themselves. A path
  in LIST under `fixtures/ooamp-card/` is left out and counted (the owner's seed for the OO-Amp
  card, 2026-11-28); every other fixtures folder stays protected.
