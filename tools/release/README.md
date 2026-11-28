# Release tools

Used when the emulator goes to the site and when a card goes into the disk catalog
(the records: hw/oodos.md and the site's deploy notes).

- `make_gwbasic_card.sh DEMO.img[.gz] GWDIR BASICDIR README_SECTION LABEL OUT.img.gz` builds a
  GW-BASIC card for the catalog: the demo card, GWBASIC.COM and .OVL, `basic/*.bas` (names cut to
  8.3; `SKIP=` names programs to leave off) and `gwbasic-readme-section.txt` in README.TXT. Needs
  Docker.
- `gwbasic-readme-section.txt` is the card README's GW-BASIC section, as on the 0.7f card.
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
