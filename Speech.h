/****************************************************************************/
/*** Speech.h - SP0256-AL2 speech synthesizer modules for ADAMEm          ***/
/***                                                                      ***/
/*** Lundy (Pearson) ADAM Speech Synthesizer: ports 43H-45H               ***/
/*** EVE SS-CC speech card (SP0256 behind an 8255 PPI): ports 48H-4BH     ***/
/***                                                                      ***/
/*** -speech 0|1|2 selects none / Lundy / EVE. The chip voice needs the   ***/
/*** SP0256-AL2 mask ROM (sp0256-al2.bin, not included).                  ***/
/****************************************************************************/

#ifndef SPEECH_H
#define SPEECH_H

#include "Z80.h"

#define SPEECH_NONE  0
#define SPEECH_LUNDY 1
#define SPEECH_EVE   2

#ifndef SPEECH_DEFAULT
#define SPEECH_DEFAULT SPEECH_NONE
#endif

extern int   SpeechMode;            /* SPEECH_NONE / _LUNDY / _EVE          */
extern char *SpeechRomFile;         /* -speechrom, or NULL to search        */

void Speech_SetProgramPath (const char *path); /* emulator's folder, for the ROM */
void Speech_Start (void);           /* load the ROM; after option parsing   */
void Speech_Reset (void);           /* power-on reset of the module         */
void Speech_Sync (void);            /* run the chip up to Z80_CyclesNow()   */

/* Port handlers, installed by StartColeco() for the selected module */
void Speech_Out43 (byte Val);       /* Lundy: allophone                     */
byte Speech_In44 (void);            /* Lundy: bit 0 = busy                  */
void Speech_Out45 (byte Val);       /* Lundy: reset                         */
byte Speech_In44Eve (void);         /* EVE fitted: 44H reads 0 (see .c)     */
void Speech_Out48 (byte Val);       /* EVE 8255 port A: allophone           */
void Speech_Out49 (byte Val);       /* EVE 8255 port B: bit 7 = ALD strobe  */
void Speech_Out4A (byte Val);       /* EVE 8255 port C                      */
void Speech_Out4B (byte Val);       /* EVE 8255 control                     */
byte Speech_In48 (void);
byte Speech_In49 (void);
byte Speech_In4A (void);            /* bit 0 = 1 ready, 0 busy              */

/* Audio thread: the speech level at emulated time t (Z80 T-states),
   -1.0 .. +1.0. */
float Speech_AudioSample (unsigned t);

#ifdef SPEECH_TESTLOG
void Speech_TestMix (const short *buf,int n); /* test builds: mix to a file */
#endif

#endif
