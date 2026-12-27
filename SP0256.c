/* license:BSD-3-Clause
   copyright-holders:Joseph Zbiciak, Tim Lindner

   SP0256.c - General Instrument SP0256-AL2 Narrator Speech Processor.

   Derived from the SP0256 emulation in MAME (src/devices/sound/sp0256.cpp)
   by Joe Zbiciak and Tim Lindner, used under the BSD-3-Clause licence.
   The coefficient table and microsequencer data-format tables are
   reproduced verbatim in SP0256Tab.h. C port for ADAMEm of the ADAM+
   single-instance, internal-ROM-only version.

   Redistribution and use in source and binary forms, with or without
   modification, are permitted provided that the following conditions are
   met: (1) redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer; (2)
   redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution; (3) neither the
   name of the copyright holder nor the names of its contributors may be
   used to endorse or promote products derived from this software without
   specific prior written permission. THIS SOFTWARE IS PROVIDED "AS IS",
   WITHOUT ANY EXPRESS OR IMPLIED WARRANTIES. */

#include <stdio.h>
#include <string.h>
#include "SP0256.h"

/* 1 = 14-bit output (cleaner); 0 = the chip's own 8-bit DAC (grainier). */
#ifndef SP0256_HIGH_QUALITY
#define SP0256_HIGH_QUALITY 1
#endif

typedef unsigned char  sp_u8;
typedef signed char    sp_s8;
typedef unsigned short sp_u16;
typedef short          sp_s16;
typedef unsigned int   sp_u32;

/* the tables use these names */
#define int16_t  sp_s16
#define uint16_t sp_u16

/* Microsequencer parameter register indices. */
enum { AM = 0, PR, B0, F0, B1, F1, B2, F2, B3, F3, B4, F4, B5, F5, IA, IP };

/* Control-word packing for the data-format table. */
#define CR(l, s, p, d, f, c5, ca)   \
    (                               \
        (((l)  & 15) <<  0) |       \
        (((s)  & 15) <<  4) |       \
        (((p)  & 15) <<  8) |       \
        (((d)  &  1) << 12) |       \
        (((f)  &  1) << 13) |       \
        (((c5) &  1) << 14) |       \
        (((ca) &  1) << 15)         \
    )

#define CR_DELTA  CR(0, 0, 0, 1, 0, 0, 0)
#define CR_FIELD  CR(0, 0, 0, 0, 1, 0, 0)
#define CR_CLR5   CR(0, 0, 0, 0, 0, 1, 0)
#define CR_CLRA   CR(0, 0, 0, 0, 0, 0, 1)
#define CR_LEN(x) ((x) & 15)
#define CR_SHF(x) (((x) >> 4) & 15)
#define CR_PRM(x) (((x) >> 8) & 15)

#include "SP0256Tab.h"

#undef int16_t
#undef uint16_t

#define PER_PAUSE 64                /* equivalent timing period for pauses  */
#define PER_NOISE 64                /* equivalent timing period for noise   */

static sp_u8  rom[2048];
static int    rom_ok;

/* microsequencer */
static sp_u32 pc;                   /* bit address in the 64 KB speech space */
static sp_u32 stack;
static sp_u32 page = 0x1000u << 3;
static sp_u8  ald;
static int    ald_pending;
static int    halted = 1;
static int    mode;

/* LPC-12 filter */
static struct {
    int    rpt, cnt;
    sp_u16 per, rng;
    int    amp;
    sp_s16 f_coef[6];
    sp_s16 b_coef[6];
    sp_s16 z_data[6][2];
    sp_u8  r[16];
    int    interp;
} f;

static sp_s16 iq (sp_u8 x)
{
    return (x & 0x80) ? qtbl[0x7F & (sp_u8)(-(int)x)] : (sp_s16)-qtbl[x];
}

static sp_s16 limit (int s)
{
#if SP0256_HIGH_QUALITY
    if (s >  8191) return  8191;
    if (s < -8192) return -8192;
#else
    if (s >  127) return  127;
    if (s < -128) return -128;
#endif
    return (sp_s16)s;
}

static void regdec (void)
{
    int i;
    f.amp = (f.r[0] & 0x1F) << ((f.r[0] & 0xE0) >> 5);
    f.cnt = 0;
    f.per = f.r[1];
    for (i = 0; i < 6; i++)
    {
        f.b_coef[i] = iq (f.r[2 + 2 * i]);
        f.f_coef[i] = iq (f.r[3 + 2 * i]);
    }
    f.interp = (f.r[14] != 0) || (f.r[15] != 0);
}

static sp_u32 bitrev32 (sp_u32 v)
{
    v = ((v & 0xFFFF0000u) >> 16) | ((v & 0x0000FFFFu) << 16);
    v = ((v & 0xFF00FF00u) >>  8) | ((v & 0x00FF00FFu) <<  8);
    v = ((v & 0xF0F0F0F0u) >>  4) | ((v & 0x0F0F0F0Fu) <<  4);
    v = ((v & 0xCCCCCCCCu) >>  2) | ((v & 0x33333333u) <<  2);
    v = ((v & 0xAAAAAAAAu) >>  1) | ((v & 0x55555555u) <<  1);
    return v;
}

/* Fetch len bits from the mask ROM, LSB first. The ROM sits at
   1000H-17FFH of the chip's address space. */
static sp_u32 getb (int len)
{
    sp_u32 idx = ((pc >> 3) - 0x1000) & 0x7FF;
    sp_u32 d0 = rom[idx];
    sp_u32 d1 = rom[(idx + 1) & 0x7FF];
    sp_u32 data = ((d1 << 8) | d0) >> (pc & 7);
    pc += len;
    return data & ((1u << len) - 1);
}

static void micro (void)
{
    while (f.rpt <= 0)
    {
        sp_u8 immed4, opcode;
        int repeat = 0, ctrl_xfer = 0, i, idx0, idx1;

        if (halted && ald_pending)          /* pick up a pending ALD        */
        {
            pc = (0x1000u << 3) | ((sp_u32)ald << 4);
            halted = 0;
            ald_pending = 0;
            ald = 0;
            memset (f.r, 0, sizeof f.r);
        }

        if (halted)
        {
            f.rpt = 1;
            memset (f.r, 0, sizeof f.r);
            regdec ();
            return;
        }

        immed4 = (sp_u8)getb (4);
        opcode = (sp_u8)getb (4);

        switch (opcode)
        {
            case 0x0:                       /* SETPAGE / RTS                */
                if (immed4)
                    page = bitrev32 (immed4) >> 13;
                else
                {
                    sp_u32 btrg = stack;
                    stack = 0;
                    if (!btrg) { halted = 1; pc = 0; }
                    else pc = btrg;
                    ctrl_xfer = 1;
                }
                break;

            case 0xD:                       /* CALL                         */
            case 0xE:                       /* JUMP                         */
            {
                sp_u32 lo = getb (8);
                sp_u32 btrg = page | (bitrev32 (immed4) >> 17) | (bitrev32 (lo) >> 21);
                if (opcode == 0xD)
                    stack = (pc + 7) & ~7u;
                pc = btrg;
                ctrl_xfer = 1;
                break;
            }

            case 0x1:                       /* SETMODE                      */
                mode = ((immed4 & 8) >> 2) | (immed4 & 4) | ((immed4 & 3) << 4);
                break;

            default:
                repeat = immed4 | (mode & 0x30);
                break;
        }

        if (opcode != 1)
            mode &= 0xF;

        if (ctrl_xfer || !repeat)
            continue;

        f.rpt = repeat + 1;

        i = (opcode << 3) | (mode & 6);
        idx0 = sp0256_df_idx[i++];
        idx1 = sp0256_df_idx[i];
        if (idx0 < 0 || idx1 < 0 || idx1 < idx0)
            continue;

        for (i = idx0; i <= idx1; i++)
        {
            sp_u16 cr = sp0256_datafmt[i];
            int len = CR_LEN (cr);
            int shf = CR_SHF (cr);
            int prm = CR_PRM (cr);
            sp_s8 value;

            if (cr & CR_CLRA)
                memset (f.r, 0, sizeof f.r);
            if (cr & CR_CLR5)
                f.r[B5] = f.r[F5] = 0;

            if (!len)
                continue;

            value = (sp_s8)getb (len);

            if ((cr & CR_DELTA) && (value & (1 << (len - 1))))
                value = (sp_s8)((sp_u8)value | (sp_u8)(0xFFu << len));

            if (shf)
                value = (sp_s8)((sp_u8)value << shf);

            if (cr & CR_FIELD)
            {
                f.r[prm] &= (sp_u8)~(~0u << shf);
                f.r[prm] |= (sp_u8)value;
                continue;
            }
            if (cr & CR_DELTA)
            {
                f.r[prm] = (sp_u8)(f.r[prm] + value);
                continue;
            }
            f.r[prm] = (sp_u8)value;
        }

        if (opcode == 0xF)                  /* PAUSE                        */
            f.r[PR] = PER_PAUSE;

        regdec ();
        break;
    }
}

int SP0256_LoadRom (const char *path)
{
    FILE *fp;
    size_t n;

    rom_ok = 0;
    memset (rom, 0, sizeof rom);
    if (!path || !*path)
        return 0;
    fp = fopen (path, "rb");
    if (!fp)
        return 0;
    n = fread (rom, 1, sizeof rom, fp);
    fclose (fp);
    if (n != sizeof rom)
    {
        memset (rom, 0, sizeof rom);
        return 0;
    }
    rom_ok = 1;
    SP0256_Reset ();
    return 1;
}

int SP0256_RomLoaded (void)
{
    return rom_ok;
}

void SP0256_Reset (void)
{
    pc = 0;
    stack = 0;
    page = 0x1000u << 3;
    ald = 0;
    ald_pending = 0;
    halted = 1;
    mode = 0;
    memset (&f, 0, sizeof f);
    f.rng = 1;
    regdec ();
    f.rpt = 0;
}

void SP0256_ALD (int allophone)
{
    /* The chip latches the address and starts on its next idle cycle. */
    ald = (sp_u8)(allophone & 0x3F);
    ald_pending = 1;
    if (halted)
        micro ();
}

int SP0256_Busy (void)
{
    return !halted || ald_pending;
}

short SP0256_NextSample (void)
{
    int samp = 0, do_int = 0, acc, j;

    if (f.rpt <= 0)
        micro ();

    if (halted && f.rpt <= 0)
        return 0;

    if (f.per)
    {
        if (f.cnt <= 0)
        {
            f.cnt += f.per;
            samp = f.amp;
            f.rpt--;
            do_int = f.interp;
            for (j = 0; j < 6; j++)
                f.z_data[j][0] = f.z_data[j][1] = 0;
        }
        else
        {
            samp = 0;
            f.cnt--;
        }
    }
    else
    {
        int bit;
        if (--f.cnt <= 0)
        {
            do_int = f.interp;
            f.cnt = PER_NOISE;
            f.rpt--;
            for (j = 0; j < 6; j++)
                f.z_data[j][0] = f.z_data[j][1] = 0;
        }
        bit = (f.rng & 1) != 0;
        f.rng = (sp_u16)((f.rng >> 1) ^ (bit ? 0x4001 : 0));
        samp = bit ? f.amp : -f.amp;
    }

    if (do_int)
    {
        f.r[0] = (sp_u8)(f.r[0] + f.r[14]);
        f.r[1] = (sp_u8)(f.r[1] + f.r[15]);
        f.amp = (f.r[0] & 0x1F) << ((f.r[0] & 0xE0) >> 5);
        f.per = f.r[1];
    }

    if (f.rpt <= 0)
        return 0;

    acc = (sp_s16)samp;
    for (j = 0; j < 6; j++)
    {
        acc += ((int)f.b_coef[j] * (int)f.z_data[j][1]) >> 9;
        acc += ((int)f.f_coef[j] * (int)f.z_data[j][0]) >> 8;
        f.z_data[j][1] = f.z_data[j][0];
        f.z_data[j][0] = (sp_s16)acc;
    }

#if SP0256_HIGH_QUALITY
    return (short)(limit ((sp_s16)acc) << 2);
#else
    return (short)(limit ((sp_s16)acc >> 4) << 8);
#endif
}
