/** ADAMEm: Coleco ADAM emulator ********************************************/
/**                                                                        **/
/**                                Extras.h                                **/
/**                                                                        **/
/** Tools added to this fork: Telnet AT-command modem (ports 5EH/5FH), PDF **/
/** printer, WAV recording, memory dumps, typing a text file, blank disk   **/
/** and tape images.                                                       **/
/****************************************************************************/
#ifndef EXTRAS_H
#define EXTRAS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Called once per emulated frame (keyboard typing, modem sockets) */
void Extras_Poll (void);
/* Called when the emulator quits: closes the PDF, WAV and modem */
void Extras_Close (void);

/* Modem: see Modem.h. The 8251-style ports 5EH/5FH sit in front of it. */
#include "Modem.h"

/* PDF printer: everything sent to the ADAM printer is also written as text
   pages to this file. Pdf_Start("") or NULL stops. */
int  Pdf_Start (const char *path);
void Pdf_Stop (void);
int  Pdf_Active (void);
void Pdf_Char (unsigned char c);

/* WAV recording of the final audio mix (16-bit mono) */
int  Wav_Start (const char *path,int rate);
void Wav_Stop (void);
int  Wav_Active (void);
void Wav_Feed (const void *samples,int bytes);

/* Dumps */
int  Dump_Memory (const char *path);     /* 64K as the CPU sees it */
int  Dump_VRAM (const char *path);       /* 16K VRAM               */

/* Type a text file into the running program */
int  TypeFile_Start (const char *path,int charsPerFrame);
int  TypeFile_Active (void);

/* Blank media: 160K disk, 256K tape, filled with zeros */
int  Blank_Disk (const char *path);
int  Blank_Tape (const char *path);

#ifdef __cplusplus
}
#endif
#endif
