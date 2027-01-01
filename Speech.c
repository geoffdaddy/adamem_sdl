/****************************************************************************/
/*** Speech.c - SP0256-AL2 speech synthesizer modules for ADAMEm          ***/
/***                                                                      ***/
/*** Two boards, one chip (SP0256.c):                                     ***/
/***                                                                      ***/
/*** Lundy (Pearson) ADAM Speech Synthesizer -speech 1                    ***/
/***   43H out  allophone 0..63                                           ***/
/***   44H in   bit 0 = 1 while busy, 0 when ready                        ***/
/***   45H out  reset                                                     ***/
/***   Works on a ColecoVision as well as an ADAM: pure port I/O.         ***/
/***                                                                      ***/
/*** EVE SS-CC speech card -speech 2: SP0256 behind an 8255 PPI           ***/
/***   48H port A   allophone (output)                                    ***/
/***   49H port B   bit 7 = ALD strobe (a 0->1 edge loads port A)         ***/
/***   4AH port C   bit 0 = 1 ready, 0 busy (input)                       ***/
/***   4BH control  mode set (bit 7 = 1) / port C bit set-reset           ***/
/***   This is the protocol of Amy's dual driver (coleco_voice.asm):      ***/
/***   init 4BH=81H, strobe 49H bit 7, poll 4AH bit 0.                    ***/
/***   Port B's low nibble (written 0FH / 8FH during the driver's reset)  ***/
/***   is not modelled; its function on the card is not documented here.  ***/
/***   With the card fitted, port 44H reads bit 0 = 0 ("ready") for ever: ***/
/***   seen on hardware (2026-09-11) - a game that trusts that level      ***/
/***   believes a Lundy is there. Reproduced: 44H reads 00H.              ***/
/***                                                                      ***/
/*** Timing: the chip runs on the emulator thread, in step with the Z80   ***/
/*** (Z80_CyclesNow), so BUSY / READY change at the right emulated time.  ***/
/*** Its 10 kHz samples are stamped with their Z80 time and queued for    ***/
/*** the audio thread, which plays them on the same clock as the SN76489  ***/
/*** writes (AdamSDLSound_2.c).                                           ***/
/***                                                                      ***/
/*** Without the mask ROM the module still answers: BUSY lasts for each   ***/
/*** allophone's real duration and the voice is silent, so software that  ***/
/*** detects the module still finds it.                                   ***/
/***                                                                      ***/
/*** Not saved in snapshots.                                              ***/
/****************************************************************************/

#include <stdio.h>
#include <string.h>
#include "SDL.h"
#include "Coleco.h"
#include "Speech.h"
#include "SP0256.h"

int   SpeechMode=SPEECH_DEFAULT;
char *SpeechRomFile=NULL;

static char ProgramPath[512];

#ifdef SPEECH_TESTLOG
/* Test builds only: a log of the speech ports and a dump of the voice. */
#include <stdlib.h>
static FILE *TLog,*TRaw;
static int   TOpen;
static int   TLast[256];
static void TestOpen (void)
{
 const char *e;
 if (TOpen) return;
 TOpen=1;
 memset (TLast,-1,sizeof(TLast));
 if ((e=getenv ("ADAMEM_SPEECH_LOG"))!=NULL) TLog=fopen (e,"w");
 if ((e=getenv ("ADAMEM_SPEECH_RAW"))!=NULL)
 {
  TRaw=fopen (e,"wb");
  if (TRaw) setvbuf (TRaw,NULL,_IONBF,0);
 }
}
static void TestPort (int out,int port,int val)
{
 TestOpen ();
 if (!TLog) return;
 if (!out && TLast[port]==val) return;
 if (!out) TLast[port]=val;
 fprintf (TLog,"%u %s %02X %02X\n",Z80_CyclesNow (),out? "OUT":"IN",port,val);
 fflush (TLog);
}
#define TPORT(o,p,v) TestPort (o,p,v)
static FILE *TMix;
static int   TMixOpen;
void Speech_TestMix (const short *buf,int n)
{
 const char *e;
 if (!TMixOpen)
 {
  TMixOpen=1;
  if ((e=getenv ("ADAMEM_MIX_RAW"))!=NULL) TMix=fopen (e,"wb");
 }
 if (!TMix) return;
 fwrite (buf,2,(size_t)n,TMix);
 fflush (TMix);
}
#else
#define TPORT(o,p,v)
#endif

/* Allophone durations without the ROM, in units of 0.1 ms, computed from
   the pitch / repeat values in the AL2 ROM (as in ADAM+). */
static const unsigned short QuietDur[64] = {
     64, 256, 448, 960,1984,2912,1729, 546, 768,1472, 984,1729, 455, 960,
   1274, 546,1820, 768,1365,1729,2002, 455, 637, 728, 637,1274, 819, 896,
    364,1280, 728,1729,2548, 721,1105,1274, 721,1984,1341, 819,1088,1344,
   1152,1486,2002, 819,1456,2457,1452, 910,1472,1092,2093,1729,1820, 640,
   1365,1260,2366,2002,2457, 694,1365, 502
};

/* chip clock, in Z80 T-states (emulator thread) */
static unsigned ChipTime;           /* time of the next chip sample         */
static unsigned ChipFrac;           /* 16.16 fraction of a T-state          */
static int      ChipActive;         /* producing samples                    */
static int      QuietOn;            /* no ROM: busy until QuietEnd          */
static unsigned QuietEnd;

/* EVE 8255 */
static byte PPI_A,PPI_B,PPI_C,PPI_Ctl;

/* Sample queue: emulator thread -> audio thread */
typedef struct { unsigned t; short s; } SpeechSample;
#define SPQ_SIZE 32768u              /* power of two: 3 s at 10 kHz          */
#define SPQ_MASK (SPQ_SIZE-1u)
static SpeechSample spq[SPQ_SIZE];
static SDL_atomic_t spq_head;        /* audio thread                         */
static SDL_atomic_t spq_tail;        /* emulator thread                      */

/* audio thread state */
static float AudioLevel;             /* last sample, -1..+1                  */
static float AudioSmooth;            /* one-pole low-pass of AudioLevel      */

static void Push (unsigned t,short s)
{
#ifdef SPEECH_TESTLOG
 TestOpen ();
 if (TRaw) fwrite (&s,2,1,TRaw);
#endif
 unsigned tail=(unsigned)SDL_AtomicGet (&spq_tail);
 unsigned next=(tail+1u)&SPQ_MASK;
 if (next==(unsigned)SDL_AtomicGet (&spq_head))
  return;                            /* full (no audio device): drop        */
 spq[tail].t=t;
 spq[tail].s=s;
 SDL_MemoryBarrierRelease ();
 SDL_AtomicSet (&spq_tail,(int)next);
}

/* Z80 T-states per chip sample, 16.16. Z80_IPeriod is one millisecond. */
static unsigned ChipStep (void)
{
 unsigned long long ip=(unsigned long long)(Z80_IPeriod>0? Z80_IPeriod:3580);
 return (unsigned)((ip<<16)/(SP0256_CHIP_RATE/1000));
}

void Speech_SetProgramPath (const char *path)
{
 if (!path) return;
 strncpy (ProgramPath,path,sizeof(ProgramPath)-1);
 ProgramPath[sizeof(ProgramPath)-1]='\0';
}

static int TryRom (const char *dir,const char *name)
{
 char buf[sizeof(ProgramPath)+64];
 if (strlen(dir)+strlen(name)+2>sizeof(buf)) return 0;
 strcpy (buf,dir);
 strcat (buf,name);
 return SP0256_LoadRom (buf);
}

void Speech_Start (void)
{
 static const char *names[]=
 {
  "sp0256-al2.bin","SP0256-AL2.BIN","sp0256_al2.bin","sp0256-al2.rom",
  "SP0256/sp0256-al2.bin","sp0256/sp0256-al2.bin",NULL
 };
 int i,ok=0;
 if (SpeechMode!=SPEECH_LUNDY && SpeechMode!=SPEECH_EVE)
 {
  SpeechMode=SPEECH_NONE;
  return;
 }
 if (SpeechRomFile && *SpeechRomFile)
  ok=SP0256_LoadRom (SpeechRomFile);
 for (i=0;!ok && names[i];++i)
  ok=TryRom (ProgramPath,names[i]) || TryRom ("",names[i]);
 if (Verbose)
  printf ("Speech: %s module, %s\n",
          (SpeechMode==SPEECH_LUNDY)? "Lundy (ports 43H-45H)":"EVE SS-CC (8255 at 48H-4BH)",
          ok? "SP0256-AL2 ROM loaded":"no sp0256-al2.bin: BUSY timing only, silent");
 Speech_Reset ();
}

static void ChipStop (void)
{
 if (ChipActive) Push (ChipTime,0);
 ChipActive=0;
}

void Speech_Reset (void)
{
 SP0256_Reset ();
 ChipStop ();
 QuietOn=0;
 PPI_A=PPI_B=PPI_C=0;
 PPI_Ctl=0x9B;                       /* 8255 reset: all ports input         */
 ChipTime=Z80_CyclesNow ();
 ChipFrac=0;
}

/* Run the chip up to the current Z80 time. */
void Speech_Sync (void)
{
 unsigned now,step,acc;
 if (SpeechMode==SPEECH_NONE) return;
 now=Z80_CyclesNow ();
 if (!ChipActive)
 {
  ChipTime=now;
  ChipFrac=0;
  return;
 }
 /* far behind (snapshot load, long pause): restart the clock */
 if ((int)(now-ChipTime) > Z80_IPeriod*1000) ChipTime=now;
 step=ChipStep ();
 while ((int)(now-ChipTime)>=0)
 {
  Push (ChipTime,SP0256_NextSample ());
  acc=ChipFrac+step;
  ChipTime+=acc>>16;
  ChipFrac=acc&0xFFFF;
  if (!SP0256_Busy ())
  {
   ChipStop ();
   break;
  }
 }
}

static void Load (int allophone)
{
 Speech_Sync ();
 allophone&=0x3F;
 if (SP0256_RomLoaded ())
 {
  if (!ChipActive)
  {
   ChipTime=Z80_CyclesNow ();
   ChipFrac=0;
  }
  SP0256_ALD (allophone);
  ChipActive=1;
  return;
 }
 if (QuietOn && (int)(Z80_CyclesNow ()-QuietEnd)<0)
  return;                            /* still "speaking": ignored            */
 QuietOn=1;
 QuietEnd=Z80_CyclesNow ()+(unsigned)QuietDur[allophone]*(unsigned)Z80_IPeriod/10u;
}

static int Busy (void)
{
 Speech_Sync ();
 if (SP0256_RomLoaded ()) return SP0256_Busy ();
 return QuietOn && (int)(Z80_CyclesNow ()-QuietEnd)<0;
}

/* Lundy */
void Speech_Out43 (byte Val) { TPORT (1,0x43,Val); Load (Val); }
byte Speech_In44 (void)      { byte v=Busy ()? 0x01:0x00; TPORT (0,0x44,v); return v; }
void Speech_Out45 (byte Val)
{
 (void)Val;
 TPORT (1,0x45,Val);
 Speech_Sync ();
 SP0256_Reset ();
 ChipStop ();
 QuietOn=0;
}

/* EVE */
byte Speech_In44Eve (void)   { TPORT (0,0x44,0); return 0x00; }
void Speech_Out48 (byte Val) { TPORT (1,0x48,Val); PPI_A=Val; }
void Speech_Out49 (byte Val)
{
 byte old=PPI_B;
 TPORT (1,0x49,Val);
 PPI_B=Val;
 if (!(old&0x80) && (Val&0x80)) Load (PPI_A);
}
void Speech_Out4A (byte Val) { PPI_C=Val; }
void Speech_Out4B (byte Val)
{
 TPORT (1,0x4B,Val);
 if (Val&0x80)
 {
  /* mode set: the outputs are cleared */
  PPI_Ctl=Val;
  PPI_A=PPI_B=PPI_C=0;
 }
 else
 {
  /* port C bit set / reset */
  int bit=(Val>>1)&7;
  if (Val&1) PPI_C|=(byte)(1<<bit);
  else       PPI_C&=(byte)~(1<<bit);
 }
}
byte Speech_In48 (void) { return PPI_A; }
byte Speech_In49 (void) { return PPI_B; }
byte Speech_In4A (void)
{
 /* upper half: the output latch; bits 1-3: unconnected, read high */
 byte v=(byte)((PPI_C&0xF0)|0x0E|(Busy ()? 0x00:0x01));
 TPORT (0,0x4A,v);
 return v;
}

/* Audio thread */
float Speech_AudioSample (unsigned t)
{
 unsigned head,tail;
 if (SpeechMode==SPEECH_NONE) return 0.0f;
 tail=(unsigned)SDL_AtomicGet (&spq_tail);
 SDL_MemoryBarrierAcquire ();
 head=(unsigned)SDL_AtomicGet (&spq_head);
 while (head!=tail && (int)(spq[head].t-t)<=0)
 {
  AudioLevel=(float)spq[head].s/32768.0f;
  head=(head+1u)&SPQ_MASK;
 }
 SDL_AtomicSet (&spq_head,(int)head);
 /* 10 kHz steps into 44.1 kHz: a gentle low-pass (about 4 kHz) */
 AudioSmooth+=(AudioLevel-AudioSmooth)*0.45f;
 return AudioSmooth;
}
