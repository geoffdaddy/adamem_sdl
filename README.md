# ADAMEM SDL Port using SDL 2.0 library

This is a port of Marcel de Kogel's excellent ADAMEm emulator for the Coleco ADAM computer. 
Marcel's code was laid out with good hooks for creating new drivers for various different host hardware. 
I (Geoff Oltmans) back in 2006 wanted ADAMEm to work with Windows XP, which would no longer work with 
the DOS version after a few patches and updates to Windows were installed. To future proof things a bit,
looked at the various options available at the time for graphics and sound libraries that would be 
fairly portable from the various systems at the time. SDL seemed to fit that bill. This distribution of
ADAMEm is basically the same as what you can get from Marcel's website today, but with a few additions:
Powermate IDE emulation, borrowed from BlueMSX, Super Game Module support - my own creation, composite video
filter via Blarggs ntsc library for more accurate video emulation. I also came up with my own sound emulation
routines since the original ADAMEm sources relied upon sampled sounds from real hardware. A lot of further work
done by others in the interim led to better understanding of how the SN76489AN chip generates sound, so I used
information for those various sources and datasheets to come up with something that loads the sound stream directly.

I have moved a lot of the original driver code under the Unsupported directory. That's not to say that you couldn't
use these, but I think at this point the folks that care about say a build for MS-DOS using Gravis Ultrasound is 
vanishingly small, so I don't want to spend cycles on that. Or if someone wanted to use SVGALib for Linux instead of SDL.
If you do, knock yourself out.

The SDL driver has been successfully used with Windows 10/11, Linux (Ubuntu 20.04 and greater), and Mac OS.

The Linux target can be built with 'make sdl' as long as the libsdl2 libraries are installed.

The Windows target is built using the Visual Studio solution.

Mac OS support via Xcode project (still cleaning these up, stay tuned).


## What's new in this fork

- **CVOS serial link** (`-link`): link two or more ADAMEm machines over TCP. It emulates the
  ColecoVision expansion-port communication hardware: a 16550 UART at ports 10h-17h and the
  bit-bang port at 18h. One side listens (`-link listen:4711`), the others connect
  (`-link HOST:4711`); `-link loop` is a loopback test. See [LINKPORT.md](LINKPORT.md).
  `extras/` has the fixed CVOS 0.13 source and a frame for a four-player game.
- **Menu build** (`adamemw`): a Windows menu GUI (`WinGUI.c`) with Hardware > CVOS link to another PC,
  and the built-in ROM images (`BuiltinROMs.c`).
- **Speech modules** (`-speech 1|2`, `-speechrom <file>`): the Lundy (ports 43h-45h) and EVE
  (8255 at 48h-4Bh) SP0256-AL2 speech add-ons. The SP0256 core is MAME's (BSD-3-Clause).
  The mask ROM `sp0256-al2.bin` is not included; without it only the BUSY timing runs and the
  output is silent. See [SPEECH.md](SPEECH.md).
- **Raster-bar fix**: a backdrop colour change used to repaint the whole window, so programs that
  change it on every scanline ran at about 10 frames per second. The repaint is now done once per
  frame (60 fps).
- **Video and CPU timing**: the line-by-line video modes take scanline and frame length from a profile
  (`-vtiming auto|stock|f18a|f18a18|pico9918|legacy`, `-linecycles <n>`, menu Video > Video timing). A write to VDP register 7
  shows from the pixel the beam had reached, and each border line keeps its own backdrop colour, which raster
  programs need. `-hoffset <pixels>` moves that point to match a console; `-vtiming legacy` gives the old
  behaviour. Z80 instruction costs were corrected (`LD H/L,(IX+d)`, DD/FD prefixes, undefined ED/DDCB opcodes,
  interrupt acceptance time).
- **CRT persistence** (`-persistence 0..95`, `-persistmode avg|decay`, menu Video > CRT persistence): the window
  shows a mix of each frame and the previous one, for programs that alternate pictures. Screen shots stay raw.
- **Graphics II pattern mask** (`-g2mask 0|1`, default 1): the low five bits of VDP register 3 also mask the
  pattern table, as on the chip. Use `-g2mask 0` for the old behaviour.
- **Crash fix**: the TDOS screen check read outside memory in ColecoVision mode.

Building on Windows: install the Visual Studio C++ Build Tools and the SDL2 VC development package
(set `SDL2_DIR` if it is not in `C:\SDL2-2.0.12`), then run `build_msvc.bat`; it writes `adamem.exe` and
`adamemw.exe` to `build\`. Only the Windows build has been tested with these additions; `Makefile.SDL`
lists the new files but has not been built.
