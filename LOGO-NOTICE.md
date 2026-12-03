# The One Off Endeavors logo

The One Off Endeavors logo is **not** under this repository's MIT licence. Copyright © Jefferson J. Hunt (One Off
Endeavors). **All rights reserved.** No licence to use, copy, modify or distribute the logo, or any image made from
it, is granted by the MIT licence or by anything else in this repository.

In this repository that covers:

- `components/devices/splash_rom.h`, the video card's boot-splash image, generated from the logo;
- the splash image in flash page 8 of the OO-2 kits' `bios.rom` (`oo2/0.2/` and later), and any image or video of
  the splash the emulator draws.

The code that draws the splash is MIT, as the rest of the repository; the logo it draws is not. A fork that wants a
boot splash of its own replaces the logo and rebuilds the image.
