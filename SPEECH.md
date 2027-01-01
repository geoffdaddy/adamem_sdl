# SP0256-AL2 speech modules in ADAMEm (Lundy and EVE)

ADAMEm can emulate the two SP0256-AL2 speech add-ons used with the ColecoVision and the ADAM:

| `-speech` | Module | Ports |
|---|---|---|
| `0` | none (default) | |
| `1` | Lundy (Pearson) ADAM Speech Synthesizer | `43H` out: allophone 0-63 · `44H` in: bit 0 = 1 while busy · `45H` out: reset |
| `2` | EVE SS-CC speech card (SP0256 behind an 8255 PPI) | `48H` port A: allophone · `49H` port B: bit 7 = ALD strobe (a 0 to 1 edge loads port A) · `4AH` port C: bit 0 = 1 ready, 0 busy · `4BH` control |

Both are pure port I/O, with no AdamNet involved. The ports are installed in ColecoVision and ADAM mode alike;
so far they have been tested in ColecoVision mode only.

    adamem -cv -speech 1 game.rom
    adamem -cv -speech 2 -speechrom C:\roms\sp0256-al2.bin game.rom

## The chip ROM

The voice data is inside the chip, so the emulation needs its 2 KB mask ROM. This is
`sp0256-al2.bin`: 2048 bytes, CRC32 `B504AC15`, SHA1 `E60FCB5FA16FF3F3B69D36C7A6E955744D3FEAFC`.
It is General Instrument / Microchip copyright and is **not included**.

ADAMEm looks for it in these places, in order:
1. the `-speechrom` file;
2. `sp0256-al2.bin` (also `SP0256-AL2.BIN`, `sp0256_al2.bin`, `sp0256-al2.rom`) in the emulator's folder or the working folder;
3. the same names under an `SP0256\` subfolder.

Without the ROM the module still answers. BUSY / READY last for each allophone's real duration, and the voice is
silent, so software that probes for the module still finds it.

## How it is built

| File | What |
|---|---|
| `SP0256.c/.h`, `SP0256Tab.h` | The chip: a microsequencer running the allophone program from the mask ROM, driving the 12-pole LPC filter. It is MAME's SP0256 (Joe Zbiciak, Tim Lindner, BSD-3-Clause), reduced to one chip with only its internal ROM, by way of the ADAM+ speech port. Its output is bit-identical to that port for all 64 allophones. |
| `Speech.c/.h` | The two boards, the clock and the hand-off to the audio thread. |

The hooks in the existing files are small:
- `Coleco.c`: ports installed in `StartColeco`, `Speech_Reset` on a full reset (not on the cartridge lever),
  `Speech_Sync` once per emulated millisecond in `Z80_Interrupt`.
- `AdamSDLSound_2.c`: one line in the mix (`SPEECH_PEAK` sets the level).
- `ADAMEm.c` / `Help.h`: the `-speech` and `-speechrom` options.
- `build_msvc.bat` / `Makefile.SDL`: the two new files.

**Timing.** The chip runs on the emulator thread in step with the Z80 (`Z80_CyclesNow`), so BUSY / READY change at
the right emulated time, whatever the audio thread is doing. Each 10 kHz sample is stamped with its Z80 time and
queued (lock-free, single producer and single consumer). The audio callback plays the samples on the same
`audio_time` clock that it uses for the SN76489 / AY register writes, so voice and sound stay together. A gentle
low-pass smooths the 10 kHz steps.

**BUSY** follows the ADAM+ model: busy from the load until the allophone has finished (`!halted || pending`).

## Behaviour worth knowing

- **An EVE card fools a Lundy level test.** With the EVE card fitted, port `44H` reads bit 0 = 0 ("ready") for ever.
  This was seen on hardware (a game showed "speech module detected" with an EVE card and spoke into nothing).
  `-speech 2` reproduces it: `44H` reads `00H`. A correct detection demands a change that the chip makes in answer to a write.
- **EVE port B low nibble.** Drivers write `8FH` / `0FH` there during reset. Its function on the card is not
  documented, and it is not modelled. Only bit 7 (ALD) is.
- **No module and open bus.** ADAMEm's unmapped-port read (`InpNo`) returns the IN instruction's operand byte.
  `IN A,(4AH)` therefore reads `4AH`, whose bit 0 is 0, so an EVE identification routine that only waits for
  READY to drop reports EVE with no card fitted. This is existing behaviour and is unchanged here.
- Not saved in snapshots.

## Verified (2026-12-01, `-cv`)

- Chip core: all 64 allophones rendered by `SP0256.c` and by the ADAM+ C++ core are byte-identical (80,917 samples).
- Star Trek speech audition ROM (Amy Studio's dual driver; checked on real hardware with both cards): `-speech 1`
  reads MODULE: LUNDY, and `-speech 2` reads MODULE: EVE.
- Target Town Rev 29D: the module test passes with Lundy and the game speaks its phrase. With EVE it speaks through
  the 8255. BUSY measured from the port log matches each allophone's ROM duration, rounded up to the game's next frame poll.
- Final mix captured from the audio callback: voice present only while allophones play, at about one SN channel's loudness.

## Test hook (developers)

Build with `/D SPEECH_TESTLOG` (`set EXTRA_DEFS=/D SPEECH_TESTLOG` before `build_msvc.bat`). Then:
- `ADAMEM_SPEECH_LOG=<file>` logs every speech port write, and every read whose value changed, with its Z80 time.
- `ADAMEM_SPEECH_RAW=<file>` dumps the chip's 10 kHz output.
- `ADAMEM_MIX_RAW=<file>` dumps the final 44.1 kHz mix.

None of this is compiled into a normal build.
