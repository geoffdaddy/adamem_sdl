/* license:BSD-3-Clause
   copyright-holders:Joseph Zbiciak, Tim Lindner

   SP0256.h - General Instrument SP0256-AL2 Narrator Speech Processor.

   A single chip, driven from its own 2 KB internal mask ROM: the
   microsequencer runs the allophone program and drives the 12-pole LPC
   filter. Derived from the SP0256 emulation in MAME
   (src/devices/sound/sp0256.cpp) by Joe Zbiciak and Tim Lindner, used under
   the BSD-3-Clause licence, by way of the ADAM+ speech port. The SPB640
   FIFO and the external-ROM bus are omitted: the Lundy and EVE boards wire
   the chip to its internal ROM only.

   The mask ROM (sp0256-al2.bin, 2048 bytes, CRC32 B504AC15) is NOT included
   and must be supplied by the user. */

#ifndef SP0256_H
#define SP0256_H

#define SP0256_CHIP_RATE 10000      /* 3.12 MHz / 312 = 10 kHz output       */

int   SP0256_LoadRom (const char *path);  /* 1 = loaded (2048 bytes)       */
int   SP0256_RomLoaded (void);
void  SP0256_Reset (void);
void  SP0256_ALD (int allophone);   /* Address LoaD: start allophone 0..63  */
int   SP0256_Busy (void);           /* 1 while an allophone runs or waits   */
short SP0256_NextSample (void);     /* one 10 kHz sample, 0 when halted     */

#endif
