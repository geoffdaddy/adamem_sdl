/** ADAMEm: Coleco ADAM emulator ********************************************/
/**                                                                        **/
/**                                ADAMEm.c                                **/
/**                                                                        **/
/** This file contains the main() function starting the emulator           **/
/**                                                                        **/
/** Copyright (C) Marcel de Kogel 1996,1997,1998,1999                      **/
/**     You are not allowed to distribute this software commercially       **/
/**     Please, notify me, if you make any changes to this file            **/
/****************************************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Coleco.h"
#include "AdamNet.h"
#include "FujiCart.h"
#include "LinkPort.h"
#include "Speech.h"
#include "Extras.h"
#include "F18A.h"
#include "WinGUI.h"
#ifdef MSDOS
#include "MSDOS.h"
#include <sys/stat.h>
#include <conio.h>
#endif
#ifdef LINUX_SVGA
#include "SVGALib.h"
#endif
#ifdef UNIX_X
#include "X.h"
#endif
#ifdef SDL
#include "AdamemSDL.h"
#endif
#include "Help.h"

/* Program title for -help output */
extern char Title[];

#define MAX_CONFIG_FILE_SIZE    16384
#define MAX_FILE_NAME           256

char *Options[]=
{
  "verbose","help","cpuspeed","ifreq", // 0..3
  "cheat","video","sound","joystick","swapbuttons", //4..8
  "expansion","calibrate","overscan","volume","soundtrack", //9..13
  "trap","os7","sensitivity","reverb","chorus","uperiod", //14..19
  "soundquality","speakerchannels","keys","printer","keypad", //20..24
  "eos","wp","diska","diskb","diskc","diskd", //25..30
  "tapea","tapeb","tapec","taped","sync","adam","cv","stereo", //31..38
  "printertype","chipset","sprite","shm","savecpu","palette", //39..44
  "ram","snap","autosnap","diskspeed","tapespeed","lpt","tdos", //45..51
  "cart","exprom", //52..53
  "idehda","idehdb","sgm","composite","NSDocumentRevisionsDebugMode", //54..58
  "fujinet", //59
  "fujicart", //60
  "vdp", //61
  "vramtiming", //62
  "link", //63
  "speech", //64
  "speechrom", //65
  "vtiming", //66
  "linecycles", //67
  "hoffset", //68
  "persistence", //69
  "persistmode", //70
  "g2mask", //71
  "modem", //72
  "pdf", //73
  NULL
};

char *AbvOptions[]=
{
  "vb","he","cs","if",
  "cheat","vi","so","js","sb",
  "ex","ca","os","vo","st",
  "trap","os7","se","re","ch","up",
  "sq","sc","ke","pr","kp",
  "eos","wp","da","db","dc","dd",
  "ta","tb","tc","td","sy","adam","cv","stereo",
  "pt","chipset","sprite","shm","savecpu","pal",
  "ram","sn","asn","ds","ts","lpt","tdos",
  "ct","er",
  "idea","ideb","sgm","comp","NSDoc",
  "fn", //59
  "fc", //60
  "vdp", //61
  "vt", //62
  "ln", //63
  "spk", //64
  "spr", //65
  "vtm", //66
  "lc", //67
  "ho", //68
  "pers", //69
  "pm", //70
  "g2m", //71
  "mo", //72
  "pd", //73
  NULL
};

#define PROGRAM_ADAMEM  0
#define PROGRAM_CVEM    1
static int Program;
static int CPUSpeed;
static int _argc;
static char *_argv[256];
#ifdef OSX
static char *osxConfigPath = "/Library/Application Support/Adamem/";
#endif
static unsigned char MainConfigFile[MAX_CONFIG_FILE_SIZE];
static unsigned char SubConfigFile[MAX_CONFIG_FILE_SIZE];
static char szTempFileName[MAX_FILE_NAME];
static char _CartName[MAX_FILE_NAME];
static char CartNameNoExt[MAX_FILE_NAME];
static char _SnapshotName[MAX_FILE_NAME];
static char _OS7File[MAX_FILE_NAME];
static char _EOSFile[MAX_FILE_NAME];
static char _WPFile[MAX_FILE_NAME];
static char _ExpRomFile[MAX_FILE_NAME];
static char _HardDisk0[MAX_FILE_NAME];
static char _HardDisk1[MAX_FILE_NAME];
static char ProgramPath[MAX_FILE_NAME];
static char ProgramName[MAX_FILE_NAME];
static int  CartNameSupplied=0;
static int  ExpRomSupplied=0;
static int  FujiNetPort=0;        /* TCP port for AdamNet-over-IP (0=disabled) */

#ifdef WIN32
static int  SkipCliOptions=0;
#ifdef WIN_GUI
static int  NetPortOpen=0;         /* AdamNet port kept across restarts  */
#endif
#endif

#ifndef MSDOS
/* Get full path name, convert all backslashes to UNIX style slashes */
static void _fixpath (char *old,char *new)
{
 strcpy (new,old);
}
#endif

#ifdef MSDOS
static void ParseSpeakerChannels (char *p)
{
 int i,a;
 memset (spk_channels,0,sizeof(spk_channels));
 for (i=0;i<4&&p;++i)
 {
  a=atoi(p);
  if (a<0 || a>4)
   a=0;
  spk_channels[i]=a;
  p=strchr(p,',');
  if (p)
  {
   *p='\0';
   ++p;
  }
 }
}
#endif

/* Nonzero if name ends with ext (".ddp"), any letter case. */
static int HasExtension (const char *name,const char *ext)
{
 size_t n=strlen(name),e=strlen(ext),i;
 if (n<e) return 0;
 for (i=0;i<e;++i)
 {
  char a=name[n-e+i],b=ext[i];
  if (a>='A' && a<='Z') a=(char)(a-'A'+'a');
  if (a!=b) return 0;
 }
 return 1;
}

/* Media files named without an option. A .ddp is an ADAM tape image and a
   .dsk an ADAM disk image: each goes in the first drive of its kind that no
   option has taken (normally drive 1). Options are parsed several times
   (config files, then the command line), so a name already in a drive is
   left alone. An explicit -tapeX / -diskX option counts as a mention: it
   keeps its drive, and the unnamed image moves to the next free one. */
static char *PositionalName[2]={NULL,NULL};   /* 0 tape, 1 disk */

static char **MediaSlots (int kind)
{
 return kind? DiskName:TapeName;
}

/* An explicit option for drive d of kind (0 tape, 1 disk). */
static void SetMediaOption (int kind,int d,char *name)
{
 char **slot=MediaSlots (kind);
 int i;
 if (slot[d] && slot[d]==PositionalName[kind] && strcmp (name,slot[d]))
 {
  for (i=0;i<4;++i)
   if (i!=d && !slot[i]) { slot[i]=PositionalName[kind]; break; }
 }
 slot[d]=name;
}

/* Returns nonzero if name was taken as a tape or disk image. */
static int PositionalMedia (char *name)
{
 char **slot;
 int kind,i;
 if (HasExtension (name,".ddp")) kind=0;
 else if (HasExtension (name,".dsk")) kind=1;
 else return 0;
 slot=MediaSlots (kind);
 PositionalName[kind]=name;
 for (i=0;i<4;++i)
  if (slot[i] && !strcmp (slot[i],name)) return 1;
 for (i=0;i<4;++i)
  if (!slot[i]) { slot[i]=name; return 1; }
 printf ("No free %s drive for '%s'\n",kind? "disk":"tape",name);
 return 1;
}

static int ParseOptions (int argc,char *argv[])
{
 int N,I,J,tmp;
 int misparm;
 for(N=1,I=0;N<argc;N++)
 {
  misparm=0;
  if(*argv[N]!='-')
   if (PositionalMedia (argv[N]))
    ;                                  /* a .ddp or .dsk: a drive, not the cartridge */
   else switch(I++)
   {
    case 0:  CartName=argv[N];
             break;
    default: printf("Excessive filename '%s'\n",argv[N]);
             return 0;
   }
  else
  {    
   for(J=0;Options[J];J++)
    if(!strcmp(argv[N]+1,Options[J])) break;
   if (!Options[J])
    for(J=0;AbvOptions[J];J++)
     if(!strcmp(argv[N]+1,AbvOptions[J])) break;
   switch(J)
   {
    case 0:  N++;
             if(N<argc)
              Verbose=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 1:  printf ("%s\n"
                     "Copyright (C) 1996  Marcel de Kogel\n"
#ifdef SDL
					 "SDL Driver Copyright (C) 2006-2020 Geoff Oltmans\n"
#endif
					 "Usage: %s [-option1 [-option2...]] [filename]\n"
                     "[filename] = name of the file to load as a cartridge [CART.ROM],\n"
                     "             a .ddp tape image or a .dsk disk image (first free\n"
                     "             drive of that kind)\n"
                     "[-option]  =\n",Title,ProgramName);
             tmp=5;
             for(J=0;HelpText[J];J++)
             {
              if (HelpText[J][0]=='A')
              {
               if (Program==PROGRAM_ADAMEM)
               {
                puts (HelpText[J]+1);
                ++tmp;
               }
              }
              else if (HelpText[J][0]=='C')
              {
               if (Program==PROGRAM_CVEM)
               {
                puts (HelpText[J]+1);
                ++tmp;
               }
              }
              else
              {
               puts(HelpText[J]);
               ++tmp;
              }
#if defined(MSDOS) || defined(LINUX_SVGA)
              if (tmp==24)
              {
               printf ("-- More --");
               fflush (stdout);
#ifdef MSDOS
               getch();
#else
               fgetc (stdin);
#endif
               fflush (stdin);
               printf ("\n\n");
               tmp=1;
              }
#endif
             }
             return 0;
    case 2:  N++;
             if(N<argc)
              CPUSpeed=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 3:  N++;
             if(N<argc)
              IFreq=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 13: N++;
             if(N<argc)
             {
#ifdef MSDOS
              strcpy (szTempFileName,argv[N]);
              strupr (szTempFileName);
              if (!strcmp(szTempFileName,"NULL"))
               SoundName=NULL;
              else
#endif
               SoundName=argv[N];
             }
             else
              misparm=1;
             break;
    case 15: N++;
             if(N<argc)
              OS7File=argv[N];
             else
              misparm=1;
             break;
    case 19: N++;
             if(N<argc)
              UPeriod=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 25: N++;
             if(N<argc)
              EOSFile=argv[N];
             else
              misparm=1;
             break;
    case 26: N++;
             if(N<argc)
              WPFile=argv[N];
             else
              misparm=1;
             break;
    case 27: case 28: case 29: case 30:
             N++;
             if(N<argc)
              SetMediaOption (1,J-27,argv[N]);
             else
              return 0;
             break;
    case 31: case 32: case 33: case 34:
             N++;
             if(N<argc)
              SetMediaOption (0,J-31,argv[N]);
             else
              return 0;
             break;
    case 23: N++;
             if(N<argc)
              PrnName=argv[N];
             else
              misparm=1;
             break;
    case 36: EmuMode=1;
             break;
    case 37: EmuMode=0;
             break;
#ifdef SOUND
    case 6:  N++;
             if(N<argc)
              soundmode=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 12: N++;
             if(N<argc)
              mastervolume=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 20: N++;
             if(N<argc)
              soundquality=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 38: N++;
             if(N<argc)
              panning=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 17: N++;
             if(N<argc)
              reverb=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 18: N++;
             if(N<argc)
              chorus=atoi(argv[N]);
             else
              misparm=1;
             break;
#ifdef MSDOS
    case 21: N++;
             if(N<argc)
              ParseSpeakerChannels(argv[N]);
             else
              misparm=1;
             break;
#else
	case 21: N++;
			 break;
#endif
#endif /* SOUND */
    case 4:  N++;
             if(N<argc)
             {
              if (CheatCount<MAX_CHEATS)
               Cheats[CheatCount++]=strtoul(argv[N],NULL,16);
              else
               printf ("WARNING: Maximum number of cheats (%d) reached\n",
                       MAX_CHEATS);
             }
             else
              misparm=1;
             break;
    case 5:  N++;
             if(N<argc)
				 videomode=atoi(argv[N]);
             else
              misparm=1;
             break;
#if defined(MSDOS) || defined(LINUX_SVGA)
    case 11: N++;
             if(N<argc)
              useoverscan=atoi(argv[N]);
             else
              misparm=1;
             break;
#else
	case 11: N++;
			break;
#endif
    case 7:  N++;
             if(N<argc)
              joystick=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 8:  N++;
             if(N<argc)
              swapbuttons=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 9:  N++;
             if(N<argc)
              expansionmode=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 10: N++;
             if(N<argc)
              calibrate=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 16: N++;
             if(N<argc)
              mouse_sens=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 22: N++;
             if(N<argc)
              szKeys=argv[N];
             else
              misparm=1;
             break;
    case 24: N++;
             if(N<argc)
              keypadmode=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 35: N++;
             if(N<argc)
              syncemu=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 39: N++;
             if(N<argc)
              PrnType=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 44: N++;
             if(N<argc)
              PalNum=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 45: N++;
             if(N<argc)
              RAMPages=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 46: N++;
             if(N<argc)
              SnapshotName=argv[N];
             else
              misparm=1;
             break;
    case 47: N++;
             if(N<argc)
              SaveSnapshot=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 48: N++;
             if(N<argc)
              DiskSpeed=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 49: N++;
             if(N<argc)
              TapeSpeed=atoi(argv[N]);
             else
              misparm=1;
             break;
    case 50: N++;
             if(N<argc)
              LPTName=argv[N];
             else
              misparm=1;
             break;
#ifdef TEXT80
    case 51: N++;
             if(N<argc)
              AutoText80=atoi(argv[N]);
             else
              misparm=1;
             break;
#endif
    case 52: N++;
             if(N<argc) {
              CartName=argv[N];
              CartNameSupplied=1;
             } else {
              misparm=1;
             }
             break;
#ifdef LINUX_SVGA
    case 40: N++;
             if(N<argc)
              chipset=atoi(argv[N]);
             else
              misparm=1;
             break;
#endif
    case 41: N++;
             if (N<argc)
              Support5thSprite=atoi(argv[N]);
             else
              misparm=1;
             break;
#ifdef UNIX_X
 #ifdef MITSHM
    case 42: N++;
             if(N<argc)
              UseSHM=atoi(argv[N]);
             else
              misparm=1;
             break;
 #endif
    case 43: N++;
             if(N<argc)
              SaveCPU=atoi(argv[N]);
             else
              misparm=1;
             break;
#endif
#ifdef DEBUG
    case 14: N++;
             if (!strcmp(argv[N],"now")) Z80_Trace=1;
             else Z80_Trap=strtoul(argv[N],NULL,16);
             break;
#endif
    case 53: N++;
             if(N<argc) {
              ExpRomFile=argv[N];
              ExpRomSupplied=1;
             } else {
              misparm=1;
             }
             break;
#ifdef IDEHD
    case 54: case 55:
             N++;
             if(N<argc) 
              HardDiskFile[J-54]=argv[N];
             else 
              misparm=1;
             break;
           
#endif
       case 56:
           N++;
           if (N < argc)
               sgmmode = atoi(argv[N]);
           else
               misparm=1;
           break;

       case 57:
           N++;
           if (N < argc)
               ntscFilter = atoi(argv[N]);
           else
               misparm=1;
           break;
       case 58:
           N++;
           break;
       case 59:                          /* -fujinet [port] : AdamNet over IP */
           /* Port is optional; default to ADAMNET_DEFAULT_PORT. Only consume the
              next argument if it looks like a port number. */
           if (N+1 < argc && argv[N+1][0]>='0' && argv[N+1][0]<='9')
               FujiNetPort = atoi(argv[++N]);
           else
               FujiNetPort = ADAMNET_DEFAULT_PORT;
           break;
       case 60:                          /* -fujicart host:port|port|off   */
           /* FujiNet ColecoVision cartridge: where fujinet-pc's Bus-over-IP
              listener is. The cartridge itself switches on by itself for any
              image carrying the FUJI claim. */
           N++;
           if (N>=argc || !FujiCart_SetEndpoint (argv[N]))
               misparm=1;
           break;
       case 61:                          /* -vdp tms9918|f18a|classic      */
           N++;
           if (N>=argc)
               misparm=1;
           else if (!strcmp (argv[N],"f18a"))
           { F18A_On=1; F18A_Chip=F18A_CHIP_F18A; }
           else if (!strcmp (argv[N],"tms9918") || !strcmp (argv[N],"tms9918a"))
           { F18A_On=1; F18A_Chip=F18A_CHIP_TMS9918; }
           else if (!strcmp (argv[N],"classic"))
               F18A_On=0;
           else
           {
               printf("-vdp: use tms9918, f18a or classic\n");
               return 0;
           }
           break;
       case 62:                          /* -vramtiming 0|1                */
           N++;
           if (N>=argc)
               misparm=1;
           else
               F18A_VramTiming=atoi (argv[N])!=0;
           break;
       case 66:                          /* -vtiming auto|stock|f18a|legacy */
           N++;
           if (N>=argc)
               misparm=1;
           else if (!strcmp (argv[N],"auto"))   F18A_Timing=F18A_TIMING_AUTO;
           else if (!strcmp (argv[N],"stock"))  F18A_Timing=F18A_TIMING_STOCK;
           else if (!strcmp (argv[N],"f18a"))   F18A_Timing=F18A_TIMING_F18A;
           else if (!strcmp (argv[N],"f18a19")) F18A_Timing=F18A_TIMING_F18A;
           else if (!strcmp (argv[N],"f18a18")) F18A_Timing=F18A_TIMING_F18A18;
           else if (!strcmp (argv[N],"pico9918")) F18A_Timing=F18A_TIMING_PICO;
           else if (!strcmp (argv[N],"legacy")) F18A_Timing=F18A_TIMING_LEGACY;
           else
           {
               printf("-vtiming: use auto, stock, f18a (same as f18a19), f18a18, pico9918 or legacy\n");
               return 0;
           }
           break;
       case 67:                          /* -linecycles <T-states per line> */
           N++;
           if (N>=argc)
               misparm=1;
           else
           {
               double lc=atof (argv[N]);
               if (lc!=0.0 && (lc<100.0 || lc>400.0))
               {
                   printf("-linecycles: 100 to 400 T-states, or 0 for the profile's own\n");
                   return 0;
               }
               F18A_LineT1000=(int)(lc*1000.0+0.5);
           }
           break;
       case 68:                          /* -hoffset <pixels>              */
           N++;
           if (N>=argc)
               misparm=1;
           else
               F18A_HOffset=atoi (argv[N]);
           break;
       case 71:                          /* -g2mask 0|1                    */
           N++;
           if (N>=argc)
               misparm=1;
           else
               F18A_G2Mask=atoi (argv[N])!=0;
           break;
       case 69:                          /* -persistence <0..100>          */
           N++;
           if (N>=argc)
               misparm=1;
           else
           {
               persistence=atoi (argv[N]);
               if (persistence<0 || persistence>100)
               {
                   printf("-persistence: 0 (off) to 100 per cent\n");
                   return 0;
               }
               if (persistence>95) persistence=95;   /* 100 would freeze the picture */
           }
           break;
       case 70:                          /* -persistmode avg|decay         */
           N++;
           if (N>=argc)
               misparm=1;
           else if (!strcmp (argv[N],"avg"))   persistmode=0;
           else if (!strcmp (argv[N],"decay")) persistmode=1;
           else
           {
               printf("-persistmode: use avg or decay\n");
               return 0;
           }
           break;
       case 72:                          /* -modem 0|1                     */
           N++;
           if (N>=argc)
               misparm=1;
           else
               Modem_Set (atoi (argv[N]));
           break;
       case 73:                          /* -pdf <file>                    */
           N++;
           if (N>=argc)
               misparm=1;
           else
               Pdf_Start (argv[N]);
           break;
       case 63:                          /* -link loop|listen:port|host:port|off */
           N++;
           if (N>=argc || !LinkPort_Set (argv[N]))
               misparm=1;
           break;
       case 64:                          /* -speech 0|1|2                  */
           N++;
           if (N>=argc)
               misparm=1;
           else
               SpeechMode=atoi (argv[N]);
           break;
       case 65:                          /* -speechrom <file>              */
           N++;
           if (N>=argc)
               misparm=1;
           else
               SpeechRomFile=argv[N];
           break;
       default: printf("Wrong option '%s'\n",argv[N]);
             return 0;
   }
   if (misparm)
   {
    printf("%s: Missing parameter\n",argv[N-1]);
    return 0;
   }
  }
 }
 return 1;
}

static int GetCartName (int argc,char *argv[])
{
 int N,I,J,tmp;
 for(N=1,I=0;N<argc;N++)
 {
  if(*argv[N]!='-')
   if (PositionalMedia (argv[N]))
    ;                                  /* a .ddp or .dsk: a drive, not the cartridge */
   else switch(I++)
   {
    case 0:  CartName=argv[N];
             CartNameSupplied=1;
             break;
    default: return 0;
   }
  else
  {    
   for(J=0;Options[J];J++)
    if(!strcmp(argv[N]+1,Options[J])) break;
   if (!Options[J])
    for(J=0;AbvOptions[J];J++)
     if(!strcmp(argv[N]+1,AbvOptions[J])) break;
   switch(J)
   {
    case 1:  return 0;
    case 2:  N++;
             tmp=0;
             if(N<argc)
              tmp=atoi(argv[N]);
             if (!tmp)
              return 0;
             break;
	case 36: case 37:
             break;
    case 59:                             /* -fujinet [port]: optional arg   */
             if (N+1<argc && argv[N+1][0]>='0' && argv[N+1][0]<='9') N++;
             break;
    case 60:                             /* -fujicart host:port             */
    case 61:                             /* -vdp tms9918|f18a               */
    case 62:                             /* -vramtiming 0|1                 */
    case 63:                             /* -link spec                      */
    case 64:                             /* -speech 0|1|2                   */
    case 65:                             /* -speechrom <file>               */
    case 66:                             /* -vtiming <profile>              */
    case 67:                             /* -linecycles <n>                 */
    case 68:                             /* -hoffset <n>                    */
    case 69:                             /* -persistence <n>                */
    case 70:                             /* -persistmode avg|decay          */
    case 71:                             /* -g2mask 0|1                     */
    case 72:                             /* -modem 0|1                      */
    case 73:                             /* -pdf <file>                     */
             N++;
             if (N>=argc)
              return 0;
             break;
    case 27: case 28: case 29: case 30:
             N++;
             if(N<argc)
              SetMediaOption (1,J-27,argv[N]);
             else
              return 0;
             break;
    case 31: case 32: case 33: case 34:
             N++;
             if(N<argc)
              SetMediaOption (0,J-31,argv[N]);
             else
              return 0;
             break;
	case 52: N++;
             if(N<argc) {
              CartName=argv[N];
              CartNameSupplied=1;
             } else
			   return 0;
             break;
#if defined(MSDOS) || defined(LINUX_SVGA)
    case 4: case 11:
#endif
#ifdef LINUX_SVGA
    case 40:
#endif
#ifdef UNIX_X
 #ifdef MITSHM
    case 42:
 #endif
    case 43:
#endif
#ifdef SOUND
    case 6: case 12: case 20:
    case 38: case 17: case 18:
#ifdef MSDOS
    case 21:
#endif
#endif
    case 5: case 7: case 8: case 9: case 10:
    case 16: case 22: case 24: case 35:
    case 0: case 3: case 13: case 15: case 19:
    case 23: case 25: case 26: case 39: case 41: case 44:
    case 45: case 46: case 47: case 48: case 49: case 50:
    case 53: case 54: case 55: case 56: case 57:
#ifdef TEXT80
    case 51:
#endif
#ifdef DEBUG
    case 14:
#endif
             N++;
             if (N>=argc)
              return 0;
             break;
    default: return 0;
   }
  }
 }
 return 1;
}

/* One option or value per word; "double quotes" keep spaces in a word */
static void LoadConfigFile (char *szFileName,unsigned char *ptr)
{
 FILE *infile;
 size_t n;
 infile=fopen (szFileName,"rb");
 if (infile==NULL)
  return;
 n=fread (ptr,1,MAX_CONFIG_FILE_SIZE-1,infile);
 ptr[n]='\0';
 fclose (infile);
 while (*ptr && _argc<255)
 {
  while (*ptr && *ptr<=' ')
   ++ptr;
  if (*ptr=='"')
  {
   _argv[_argc++]=(char *)++ptr;
   while (*ptr && *ptr!='"')
    ++ptr;
   if (*ptr)
    *ptr++='\0';
  }
  else if (*ptr)
  {
   _argv[_argc++]=(char *)ptr;
   while (*ptr && *ptr>' ')
    ++ptr;
   if (*ptr)
    *ptr++='\0';
  }
 }
}

static void FixFileNames (void)
{
 char *p=NULL,*q=NULL,*x=NULL;
 int i;
 CartNameNoExt[0]='\0';
 if (!CartNameSupplied)
 {
  for (i=0;i<2;++i)
   if (DiskName[i]) { _fixpath (DiskName[i],CartNameNoExt); break; }
  if (CartNameNoExt[0]=='\0')
   for (i=0;i<2;++i)
    if (TapeName[i]) { _fixpath (TapeName[i],CartNameNoExt); break; }
 }
 if (CartNameNoExt[0]=='\0')
  _fixpath (CartName,CartNameNoExt);
 p=CartNameNoExt;
 q=strchr(CartNameNoExt,'/');
 while (q)                      /* get last '/' */
 {
  p=++q;
  q=strchr(q,'/');
 };
 q=NULL;
 while ((p=strchr(p,'.'))!=NULL) /* get last '.' */
 {
  q=p;
  ++p;
 }
 if (q)                         /* remove extension */
  *q='\0';

 p=CartName;
 q=strchr(CartName,'/'); if (!q) x=strchr(CartName,'\\');
 while (q)                      /* get last '/' */
 {
  p=++q;
  x=strchr(q,'/'); if (!x) x=strchr(q,'\\');
  q=x;
 };
 q=NULL;
 while ((p=strchr(p,'.'))!=NULL) /* get last '.' */
 {
  q=p;
  ++p;
 }
 strcpy (_CartName,CartName);
 if (!q)
  strcat (_CartName,".rom");
 CartName=_CartName;
}

static void FixROMPath (char **file,char *storage)
{
 char *p=NULL,*q=NULL;
 if (!strchr(*file,'/') && !strchr(*file,'\\'))
 {      /* If no path is given, assume emulator path */
  strcpy (storage,ProgramPath);
#ifdef OSX
  strcat(storage,"../Resources/");
#endif
  strcat (storage,*file);
 }
 else
 {
  _fixpath (*file,storage);
 }
 p=storage;
 q=strchr(storage,'/');
 while (q)                      /* get last '/' */
 {
  p=++q;
  q=strchr(q,'/');
 };
 q=NULL;
 while ((p=strchr(p,'.'))!=NULL) /* get last '.' */
 {
  q=p;
  ++p;
 }
 if (!q)                       /* Default extension='.rom' */
  strcat (storage,".rom");
 *file=storage;
}

static void GetPath (char *szFullPath,char *szPath,char *szFile)
{
 char *p,*q;
 strcpy (szPath,szFullPath);
 p=szPath;
 for (q=szPath;*q;++q)          /* after the last '/' or '\\' */
  if (*q=='/' || *q=='\\') p=q+1;
 if (szFile)
 {
  strcpy (szFile,p);
  *p='\0';                      /* remove filename */
  p=szFile;
  q=NULL;
  while ((p=strchr(p,'.'))!=NULL) /* get last '.' */
  {
   q=p;
   ++p;
  }
  if (q) *q='\0';               /* remove extension */
 }
 else
  *p='\0';                      /* remove filename */

}

#ifdef WIN_GUI
/****************************************************************************/
/** adamemw.exe: a new machine in the same window                          **/
/** The options are parsed again from their start-up values, so a restart **/
/** behaves like a fresh start without closing the window.                **/
/****************************************************************************/
#define START_VALUES \
 V(Verbose) V(CPUSpeed) V(IFreq) V(UPeriod) V(CheatCount) V(Cheats) \
 V(sgmmode) V(EmuMode) V(CartName) V(CartNameSupplied) V(EOSFile) \
 V(ExpRomFile) V(ExpRomSupplied) V(OS7File) V(WPFile) V(HardDiskFile) \
 V(DiskName) V(TapeName) V(PositionalName) V(SnapshotName) V(PrnName) \
 V(LPTName) V(SoundName) V(SaveSnapshot) V(RAMPages) V(DiskSpeed) \
 V(TapeSpeed) V(syncemu) V(Z80_Trap) V(Z80_Trace) V(videomode) \
 V(AutoText80) V(PalNum) V(Support5thSprite) V(ntscFilter) V(F18A_On) \
 V(F18A_Chip) V(F18A_VramTiming) V(F18A_G2Mask) V(F18A_Timing) V(F18A_LineT1000) \
 V(F18A_HOffset) V(persistence) V(persistmode) V(calibrate) V(expansionmode) \
 V(joystick) V(keypadmode) V(mouse_sens) V(swapbuttons) V(szKeys) \
 V(mastervolume) V(soundmode) V(soundquality) V(panning) V(reverb) \
 V(chorus) V(PrnType) V(FujiNetPort) V(SkipCliOptions) V(SaveCPU)

static struct { void *p; size_t n; void *copy; } StartValue[]=
{
#define V(x) { (void *)&(x),sizeof(x),NULL },
 START_VALUES
#undef V
};
#define N_START_VALUES ((int)(sizeof(StartValue)/sizeof(StartValue[0])))

static void SaveStartValues (void)
{
 int i;
 for (i=0;i<N_START_VALUES;++i)
 {
  StartValue[i].copy=malloc (StartValue[i].n);
  if (StartValue[i].copy) memcpy (StartValue[i].copy,StartValue[i].p,StartValue[i].n);
 }
}

static void RestoreStartValues (void)
{
 char ep[160];
 int i;
 for (i=0;i<N_START_VALUES;++i)
  if (StartValue[i].copy) memcpy (StartValue[i].p,StartValue[i].copy,StartValue[i].n);
 sprintf (ep,"%s:%d",FUJICART_DEFAULT_HOST,FUJICART_DEFAULT_PORT);
 FujiCart_SetEndpoint (ep);
 LinkPort_Set ("off");
}

/* Change the cartridge in the running machine, as with a real one: the  */
/* new image goes in and the machine is reset. Returns 0 when a restart  */
/* is needed instead: a per-cartridge options file (old or new) may      */
/* change the machine. file==NULL removes the cartridge.                 */
int ADAMEm_ChangeCart (const char *file)
{
 static char name[MAX_FILE_NAME];
 FILE *f;
 byte *buf;
 long size;
 int i;
 strcpy (szTempFileName,CartNameNoExt);
 strcat (szTempFileName,".cfg");
 if ((f=fopen (szTempFileName,"rb"))!=NULL) { fclose (f); return 0; }
 if (file)
 {
  f=fopen (file,"rb");
  if (!f) return 0;
  fseek (f,0L,SEEK_END);
  size=ftell (f);
  fseek (f,0L,SEEK_SET);
  if (size<=0 || size>1024*1024) { fclose (f); return 0; }
  buf=(byte *)malloc (size);
  if (!buf) { fclose (f); return 0; }
  size=(long)fread (buf,1,size,f);
  fclose (f);
  strncpy (name,file,sizeof(name)-1);
  name[sizeof(name)-1]='\0';
  CartName=name;
  CartNameSupplied=1;
 }
 else
 {
  buf=NULL; size=0;
  CartName="CART.rom";
  CartNameSupplied=0;
 }
 FixFileNames ();
 strcpy (szTempFileName,CartNameNoExt);
 strcat (szTempFileName,".cfg");
 if ((f=fopen (szTempFileName,"rb"))!=NULL)
 {
  fclose (f);
  free (buf);
  return 0;
 }
 if (buf)
 {
  Coleco_InstallCart (buf,(int)size);
  free (buf);
  for (i=0;i<CheatCount;++i)
   Coleco_PatchCart ((Cheats[i]>>8)&0x7FFF,Cheats[i]&255);
  if (Verbose) printf ("Cartridge %s: %ld bytes\n",CartName,size);
 }
 else
 {
  Coleco_RemoveCart ();
  if (Verbose) puts ("Cartridge removed");
 }
 strcpy (szBitmapFile,CartNameNoExt);
 strcat (szBitmapFile,".b00");
 strcpy (szSnapshotFile,CartNameNoExt);
 strcat (szSnapshotFile,".s00");
 NextFreeSnapshotFile ();
 ResetColeco (0);
 return 1;
}
#endif

#if defined OSX || defined WINDOWS_HOST
int SDL_main (int argc, char *argv[])
#else
int main (int argc,char *argv[])
#endif
{
 //char test;
 Verbose=1;
 CPUSpeed=100;
 IFreq=60;
 UPeriod=3;
 CheatCount=0;
 sgmmode=0;
#ifdef MSDOS
 PrnName=LPTName="PRN";
#endif
#ifdef WIN_GUI
 WinGUI_OpenLog ();
#endif
 memset (MainConfigFile,0,sizeof(MainConfigFile));
 memset (SubConfigFile,0,sizeof(SubConfigFile));
 GetPath (argv[0],ProgramPath,ProgramName);
 Speech_SetProgramPath (ProgramPath);
 if (!strcmp(ProgramName,"cvem") || !strcmp(ProgramName,"cvemx"))
 {
  EmuMode=0;
  Program=PROGRAM_CVEM;
 }
 else
 {
  EmuMode=1;
  Program=PROGRAM_ADAMEM;
 }
#ifdef WIN_GUI
 SaveStartValues ();
NewMachine:
 memset (MainConfigFile,0,sizeof(MainConfigFile));
 memset (SubConfigFile,0,sizeof(SubConfigFile));
#endif
 _argc=1;
 _argv[0]=argv[0];
/* Load Config Files */
#ifdef OSX 
 strcpy (szTempFileName,getenv("HOME"));
 strcat (szTempFileName,osxConfigPath);
#else
 strcpy (szTempFileName,ProgramPath);
#endif	
 strcat (szTempFileName,ProgramName);
 strcat (szTempFileName,".cfg");

 printf("Loading config from %s\n",szTempFileName);

#ifdef OSX
 strcpy (szJoystickFileName,osxConfigPath);
#else	
 strcpy (szJoystickFileName,ProgramPath);
#endif
 strcat (szJoystickFileName,"adamem.joy");
#ifdef SOUND
 strcpy (szSoundFileName,ProgramPath);
 strcat (szSoundFileName,"adamem.snd");
#endif
 LoadConfigFile (szTempFileName,MainConfigFile);
#ifdef WIN_GUI
 WinGUI_AddArgs (_argc-1,_argv+1);     /* the menus start from these      */
 WinGUI_AddArgs (argc-1,argv+1);
#endif
 if (!ParseOptions(_argc,_argv))
  return 1;
 GetCartName (argc,argv);
#if defined (WIN32)
//Kludge to support ADAMEmMam front end... it always passes a config file with all options in it + cart name in a .tmp file.
// emulator automatically populates CartName with this .tmp filename. ParseOptions will give us the right CartName, but then we need to fix
// CartNameNoExt to match for the rest. I'd rather not do any of this, but lots of seasoned ADAMites like to use
// ADAMEmMam, so we will fix things so it works for them until a better, updated front end becomes available and then
// we can rip this crap out... - gdo
 if(strstr(&CartName[1],".tmp"))
 {
	 SkipCliOptions=1;
	 strcpy(szTempFileName,&CartName[1]);

	 LoadConfigFile(szTempFileName,SubConfigFile);
	 if (!ParseOptions(_argc,_argv))
	  return 1;
 }
#endif
 FixFileNames ();

#if defined(MSDOS) || defined(LINUX_SVGA) || defined(SDL)
 strcpy (szBitmapFile,CartNameNoExt);
 strcat (szBitmapFile,".b00");
#endif
#if defined(MSDOS) || defined(LINUX_SVGA) || defined(UNIX_X) || defined(SDL)
 strcpy (szSnapshotFile,CartNameNoExt);
 strcat (szSnapshotFile,".s00");
#endif
 strcpy (szTempFileName,CartNameNoExt);
 strcat (szTempFileName,".cfg");
 _argc=1;

 LoadConfigFile (szTempFileName,SubConfigFile);
 if (!ParseOptions(_argc,_argv))
  return 1;
#ifdef WIN32
 if (!SkipCliOptions)
#endif
 if (!ParseOptions(argc,argv))
  return 1;
 if (SaveSnapshot && !SnapshotName)
 {
  strcpy (_SnapshotName,CartNameNoExt);
  strcat (_SnapshotName,".snp");
  SnapshotName=_SnapshotName;
 }
 FixROMPath (&OS7File,_OS7File);
 FixROMPath (&EOSFile,_EOSFile);
 FixROMPath (&WPFile,_WPFile);
 FixROMPath (&ExpRomFile,_ExpRomFile);
 if (HardDiskFile[0])
  FixROMPath (&HardDiskFile[0],_HardDisk0);
 if (HardDiskFile[1])
  FixROMPath (&HardDiskFile[1],_HardDisk1);
 if (!UPeriod) UPeriod=3;
 if (UPeriod>10) UPeriod=10;
 if (IFreq<10) IFreq=10;
 if (IFreq>200) IFreq=200;
 if (CPUSpeed>1000) CPUSpeed=1000;
 if (CPUSpeed<10) CPUSpeed=10;
 Z80_IPeriod=(3579545*CPUSpeed)/(100*1000);
 /* The ColecoVision board inserts one wait state in every M1 (opcode fetch)
    cycle, as on the MSX (a 74LS74 on /M1 drives /WAIT). */
 Z80_M1Wait=(EmuMode==0)? 1:0;
 if (PalNum<0) PalNum=0;
 if (PalNum>=NR_PALETTES) PalNum=NR_PALETTES-1;

#ifndef MSDOS
 if (!InitMachine()) 
// {
//	  printf("Press enter to continue...\n");
// test = getchar();
	 return 0;
// } else {
// printf("Press enter to continue...\n");
// test = getchar();
// }
#endif
#ifdef WIN_GUI
 if (FujiNetPort!=NetPortOpen)        /* kept open across restarts       */
 {
  if (NetPortOpen>0) AdamNet_Shutdown ();
  NetPortOpen=0;
 }
 if (FujiNetPort>0 && !NetPortOpen)
#else
 if (FujiNetPort>0)
#endif
 {
#ifdef WIN_GUI
  NetPortOpen=FujiNetPort;
#endif
  AdamNet_Init (FujiNetPort);
  /* Wait for fujinet-pc to connect before releasing the Z80, so the ADAM's
     first boot scan already sees the FujiNet drive (otherwise it drops to
     SmartWriter before fujinet has connected). */
  if (!AdamNet_WaitForConnection (30000))
   printf ("AdamNet: no fujinet-pc connected; booting anyway "
           "(press F12 to reboot once it connects).\n");
 }
 StartColeco();
#ifndef WIN_GUI
 if (FujiNetPort>0) AdamNet_Shutdown ();
#endif
 TrashColeco();
#ifndef MSDOS
 TrashMachine ();
#endif
#ifdef WIN_GUI
 {
  const char *snap;
  if (WinGUI_Restarting (&snap))      /* same window, new machine        */
  {
   static char *rargv[4];
   static char rsnap[MAX_FILE_NAME];
   RestoreStartValues ();
   argc=1;
   rargv[0]=argv[0];
   if (snap)
   {
    strncpy (rsnap,snap,sizeof(rsnap)-1);
    rsnap[sizeof(rsnap)-1]='\0';
    rargv[argc++]="-snap";
    rargv[argc++]=rsnap;
   }
   rargv[argc]=NULL;
   argv=rargv;
   goto NewMachine;
  }
  if (NetPortOpen>0) AdamNet_Shutdown ();
 }
#endif
 Extras_Close ();
 return 0;
}

