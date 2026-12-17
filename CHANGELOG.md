# Changelog

The Mac app's releases (One Off Emulator, tags `mac-<version>`), newest first. Each version's full notes are on its
tag's Gitea release; how a release is made is [docs/mac-releasing.md](docs/mac-releasing.md).

## Unreleased

The OO-2's USB card's four gamepads (issue 10), in the app and the web page: a game controller is a gamepad, by the
lowest free number, as well as a joystick as before. OODOS programs read them as input events.

The OO-2's text layer takes a cell size, columns and rows (oo-2's configurable text layer, issue 28): CELLW,
CELLH, COLS and ROWS at a layer's `+$A-$D`, latched at the vertical blank, so a program can show 80×60 text with an
8×8 font or 106×43 with a 6×11 one, the border past what the cells cover; a shape out of range shows nothing and
sets SURFBAD. DRAWTEXT takes a glyph width (its flags' bits 7-3) and heights to 32. With the registers at 0, as
every program today leaves them, the picture is unchanged.

A cycle profiler for tools and tests (issue 33): `CycleProfiler` counts exactly where a run's CPU cycles go, by
instruction, call and interrupt, with DMA and interrupt entries apart, and writes a text profile
([docs/PROFILE.md](docs/PROFILE.md)) that oocc's `util/profile/` reports on. A Session or the test API's Rig (0.13.0)
takes a caller's observer with `set_observer()`, kept through power cycles and reloads. A machine with no observer
runs as before.

## Mac app 1.4 (2026-12-13, with OODOS 2.8)

Command- and Option-arrows as the keys a Mac keyboard lacks; ⌥⇧← and ⌥⇧→ on their own, for EDIT's Compare; the
OO-2's pointer follows a single move onto the picture; OODOS 2.8's card as the one it falls back on.

## Mac app 1.3.1 (2026-12-11, with OODOS 2.7)

The OO-2's Caps Lock follows the Mac's after a program sets it; a pre-release build says "beta" in its title and
About panel.

## Mac app 1.3 (2026-12-10)

The OO-2's mouse works; Command shortcuts as Control keys (Settings ▸ Keyboard); the trademarks in the About box;
the menu bar names the app One Off Emulator.

## Mac app 1.2 (2026-12-09)

The OO-2 at launch (kit `oo2/0.12`), with the latest OODOS 2.x by the assets site's `latest.json`; Step on an idle
machine; its own icon, the OOE-6502 plate.
