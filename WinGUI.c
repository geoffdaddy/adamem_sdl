/** ADAMEm: Coleco ADAM emulator ********************************************/
/**                                                                        **/
/**                                WinGUI.c                                **/
/**                                                                        **/
/** Windows menu bar for adamemw.exe. The settings are the command line    **/
/** options themselves: they are read from adamemw.cfg and the command     **/
/** line at start-up, every option has a menu entry, and every change is   **/
/** written back to adamemw.cfg. Changes that need a new machine start a  **/
/** new one in the same window; cartridges, disks, tapes and a few others  **/
/** change at once in the running machine.                                 **/
/****************************************************************************/
#ifdef WIN_GUI

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include <SDL_syswm.h>
#include "WinGUI.h"
#include "Coleco.h"
#include "Z80.h"
#include "F18A.h"
#include "LinkPort.h"
#include "Extras.h"

extern char *Options[];                 /* ADAMEm.c: option names          */
extern char *AbvOptions[];              /* and their short forms           */
extern int swapbuttons,keypadmode;      /* AdamemSDL.c                     */
void setFullScreen (int on);            /* AdamemSDL.c                     */
int  getFullScreen (void);
void RequestSnapshot (void);            /* AdamemSDL.c                     */

#define MAXV 512

/****************************************************************************/
/** Settings: the options in effect, by full option name                   **/
/****************************************************************************/
typedef struct { char name[24]; char val[MAXV]; } Setting;

static Setting Set_[96];
static int NSet=0;
static int Adam=1;                      /* 1 ADAM, 0 ColecoVision          */
static int FujiNet=0;                   /* AdamNet over IP: 0 off, 1 on    */
static char FujiNetPort[16];
static char Cart[MAXV],Disk[4][MAXV],Tape[4][MAXV];
static char OneShot[MAXV];              /* snapshot for the next start only*/
static int Restart=0;
static char ExePath[MAX_PATH],CfgPath[MAX_PATH],DocPath[MAX_PATH];

static const char *Get (const char *name)
{
 int i;
 for (i=0;i<NSet;++i) if (!strcmp (Set_[i].name,name)) return Set_[i].val;
 return NULL;
}

static void Put (const char *name,const char *val)
{
 int i;
 for (i=0;i<NSet;++i) if (!strcmp (Set_[i].name,name)) break;
 if (!val)                              /* remove                          */
 {
  if (i<NSet) { Set_[i]=Set_[NSet-1]; --NSet; }
  return;
 }
 if (i==NSet)
 {
  if (NSet>=(int)(sizeof(Set_)/sizeof(Set_[0]))) return;
  ++NSet;
  strncpy (Set_[i].name,name,sizeof(Set_[i].name)-1);
  Set_[i].name[sizeof(Set_[i].name)-1]='\0';
 }
 strncpy (Set_[i].val,val,MAXV-1);
 Set_[i].val[MAXV-1]='\0';
}

static int OptionIndex (const char *s)
{
 int j;
 for (j=0;Options[j];++j) if (!strcmp (s,Options[j])) return j;
 for (j=0;AbvOptions[j];++j) if (!strcmp (s,AbvOptions[j])) return j;
 return -1;
}

static int Ends (const char *s,const char *ext)
{
 size_t n=strlen (s),m=strlen (ext);
 return n>=m && !_stricmp (s+n-m,ext);
}

static void Copy (char *dst,const char *src)
{
 strncpy (dst,src,MAXV-1);
 dst[MAXV-1]='\0';
}

/* Options in the order ADAMEm reads them: adamemw.cfg, then the command */
/* line. A later value replaces an earlier one, as in ADAMEm.            */
void WinGUI_AddArgs (int argc,char *argv[])
{
 int n,j,i;
 for (n=0;n<argc;++n)
 {
  const char *a=argv[n];
  if (!a || !*a) continue;
  if (a[0]=='-')
  {
   j=OptionIndex (a+1);
   if (j<0) continue;
   if (j==36) { Adam=1; continue; }                 /* -adam            */
   if (j==37) { Adam=0; continue; }                 /* -cv              */
   if (j==1) continue;                              /* -help            */
   if (j==59)                                       /* -fujinet [port]  */
   {
    FujiNet=1; FujiNetPort[0]='\0';
    if (n+1<argc && argv[n+1][0]>='0' && argv[n+1][0]<='9')
    {
     strncpy (FujiNetPort,argv[++n],sizeof(FujiNetPort)-1);
     FujiNetPort[sizeof(FujiNetPort)-1]='\0';
    }
    continue;
   }
   if (n+1>=argc) break;
   ++n;
   if (j>=27 && j<=30) { Copy (Disk[j-27],argv[n]); continue; }
   if (j>=31 && j<=34) { Copy (Tape[j-31],argv[n]); continue; }
   if (j==52) { Copy (Cart,argv[n]); continue; }
   if (j==46) continue;                             /* -snap: one start */
   Put (Options[j],argv[n]);
  }
  else                                  /* a file: by its extension        */
  {
   if (Ends (a,".ddp"))
   { for (i=0;i<4 && Tape[i][0];++i); if (i<4) Copy (Tape[i],a); }
   else if (Ends (a,".dsk"))
   { for (i=0;i<4 && Disk[i][0];++i); if (i<4) Copy (Disk[i],a); }
   else Copy (Cart,a);
  }
 }
}

static void WriteOpt (FILE *f,const char *name,const char *val)
{
 if (strchr (val,' ')) fprintf (f,"-%s \"%s\"\n",name,val);
 else fprintf (f,"-%s %s\n",name,val);
}

static void SaveCfg (void)
{
 FILE *f=fopen (CfgPath,"w");
 int i;
 static const char *dn[4]={"diska","diskb","diskc","diskd"};
 static const char *tn[4]={"tapea","tapeb","tapec","taped"};
 if (!f)
 {
  MessageBoxA (NULL,CfgPath,"ADAMEm: cannot write the options file",MB_ICONWARNING);
  return;
 }
 fprintf (f,"%s\n",Adam? "-adam":"-cv");
 for (i=0;i<NSet;++i) WriteOpt (f,Set_[i].name,Set_[i].val);
 if (FujiNet) fprintf (f,"-fujinet%s%s\n",FujiNetPort[0]? " ":"",FujiNetPort);
 if (Cart[0]) WriteOpt (f,"cart",Cart);
 for (i=0;i<4;++i)
 {
  if (Disk[i][0]) WriteOpt (f,dn[i],Disk[i]);
  if (Tape[i][0]) WriteOpt (f,tn[i],Tape[i]);
 }
 fclose (f);
}

/****************************************************************************/
/** Menu items                                                             **/
/****************************************************************************/
enum
{
 K_RADIO,                               /* option = value                  */
 K_BITS,                                /* option holds bit flags          */
 K_FILE,                                /* option = a file to open         */
 K_SAVEFILE,                            /* option = a file to write        */
 K_NOFILE,                              /* remove the option               */
 K_MACHINE,K_FUJINET,                   /* -adam/-cv, -fujinet             */
 K_CART,K_CARTOUT,K_DISK,K_DISKOUT,K_TAPE,K_TAPEOUT,
 K_ACTION                               /* see Action()                    */
};

/* What happens after a change */
#define AT_RESTART 0                    /* takes a restart                 */
#define AT_ONCE    1                    /* applied at once                 */

typedef struct
{
 UINT id;
 int kind;
 const char *opt;                       /* option name or action           */
 const char *val;                       /* value, bit, or file filter      */
 int def;                               /* 1: checked when option unset    */
 int when;
} Item;

static Item Items[400];
static int NItems=0;
static UINT NextId=1000;
static HMENU Bar=NULL;
static HWND Wnd=NULL;

static UINT AddItem (HMENU m,const char *label,int kind,const char *opt,
                     const char *val,int def,int when)
{
 Item *it;
 if (NItems>=(int)(sizeof(Items)/sizeof(Items[0]))) return 0;
 it=&Items[NItems++];
 it->id=NextId++; it->kind=kind; it->opt=opt; it->val=val;
 it->def=def; it->when=when;
 AppendMenuA (m,MF_STRING,it->id,label);
 return it->id;
}

static void Sep (HMENU m) { AppendMenuA (m,MF_SEPARATOR,0,NULL); }

static void Info (HMENU m,const char *label)
{
 AppendMenuA (m,MF_STRING|MF_GRAYED,0,label);
}

static HMENU Sub (HMENU parent,const char *label)
{
 HMENU s=CreatePopupMenu ();
 AppendMenuA (parent,MF_STRING|MF_POPUP,(UINT_PTR)s,label);
 return s;
}

/* A list of choices for one option: labels and values side by side,    */
/* 'def' is the index used when the option is not set.                  */
static void Radio (HMENU m,const char *opt,const char *const *labels,
                   const char *const *vals,int n,int def,int when)
{
 int i;
 for (i=0;i<n;++i) AddItem (m,labels[i],K_RADIO,opt,vals[i],i==def,when);
}

static int BitsValue (const Item *it)
{
 const char *v=Get (it->opt);
 return v? atoi (v):it->def;
}

/* Check marks from the current settings */
static void Refresh (void)
{
 int i;
 if (!Bar) return;
 for (i=0;i<NItems;++i)
 {
  const Item *it=&Items[i];
  int on=0;
  const char *v=it->opt? Get (it->opt):NULL;
  switch (it->kind)
  {
   case K_RADIO:   on=v? !strcmp (v,it->val):it->def; break;
   case K_BITS:    on=(BitsValue (it)&atoi (it->val))!=0; break;
   case K_FILE:
   case K_SAVEFILE:on=v && *v; break;
   case K_NOFILE:  on=!v || !*v; break;
   case K_MACHINE: on=Adam==atoi (it->val); break;
   case K_FUJINET: on=FujiNet==atoi (it->val); break;
   case K_CART:    on=Cart[0]!=0; break;
   case K_DISK:    on=Disk[atoi (it->val)][0]!=0; break;
   case K_TAPE:    on=Tape[atoi (it->val)][0]!=0; break;
   default: continue;
  }
  CheckMenuItem (Bar,it->id,MF_BYCOMMAND|(on? MF_CHECKED:MF_UNCHECKED));
 }
 DrawMenuBar (Wnd);
}

/****************************************************************************/
/** File dialogs                                                           **/
/****************************************************************************/
static int PickFile (char *out,const char *title,const char *filter,int save)
{
 OPENFILENAMEA o;
 char buf[MAX_PATH];
 buf[0]='\0';
 memset (&o,0,sizeof(o));
 o.lStructSize=sizeof(o);
 o.hwndOwner=Wnd;
 o.lpstrFilter=filter;
 o.lpstrFile=buf;
 o.nMaxFile=sizeof(buf);
 o.lpstrTitle=title;
 o.Flags=OFN_NOCHANGEDIR|(save? OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
 if (!(save? GetSaveFileNameA (&o):GetOpenFileNameA (&o))) return 0;
 Copy (out,buf);
 return 1;
}

#define F_CART  "Cartridges (*.rom;*.col;*.bin)\0*.rom;*.col;*.bin\0All files\0*.*\0"
#define F_DISK  "Disk images (*.dsk)\0*.dsk;*.dsk.gz\0All files\0*.*\0"
#define F_TAPE  "Tape images (*.ddp)\0*.ddp;*.ddp.gz\0All files\0*.*\0"
#define F_ROM   "ROM images (*.rom)\0*.rom\0All files\0*.*\0"
#define F_IMG   "Hard disk images (*.img)\0*.img\0All files\0*.*\0"
#define F_SNAP  "Snapshots (*.s0?;*.snp)\0*.s0?;*.snp\0All files\0*.*\0"
#define F_TEXT  "Text files (*.txt)\0*.txt\0All files\0*.*\0"
#define F_ANY   "All files\0*.*\0"

/****************************************************************************/
/** Applying changes                                                       **/
/****************************************************************************/
static void AskRestart (void)
{
 SaveCfg ();
 if (MessageBoxA (Wnd,"This change needs a new machine (the window stays open).\n"
                  "Restart now? (No: it is used from the next start.)",
                  "ADAMEm",MB_YESNO|MB_ICONQUESTION)==IDYES)
 {
  Restart=1;
  Z80_Running=0;
 }
}

/* Settings that take effect without a restart */
static void ApplyNow (const char *opt)
{
 const char *v=Get (opt);
 int n=v? atoi (v):0;
 if (!strcmp (opt,"vramtiming"))  F18A_VramTiming=n!=0;
 else if (!strcmp (opt,"g2mask")) F18A_G2Mask=!v || n!=0;
 else if (!strcmp (opt,"swapbuttons")) swapbuttons=n;
 else if (!strcmp (opt,"keypad")) keypadmode=n;
 else if (!strcmp (opt,"persistence")) persistence=n<0? 0:n>95? 95:n;
 else if (!strcmp (opt,"persistmode")) persistmode=v && !strcmp (v,"decay");
 SaveCfg ();
}

static void Changed (int when,const char *opt)
{
 if (when==AT_ONCE) ApplyNow (opt); else AskRestart ();
}

static void InsertDisk (int i,int tape)
{
 if (tape)
 {
  TapeClose (i);
  TapeName[i]=Tape[i][0]? Tape[i]:NULL;
  TapeOpen (i);
 }
 else
 {
  DiskClose (i);
  DiskName[i]=Disk[i][0]? Disk[i]:NULL;
  DiskOpen (i);
 }
 SaveCfg ();
}

static const char KeysText[]=
 "Joystick: arrow keys.  Left fire: V.  Right fire: C.\n"
 "Super Action buttons: X, Z.\n"
 "Keypad: 0-9 on the keyboard; = is *, - is #.\n\n"
 "F9: switch between the ADAM keyboard and the controller keypad.\n"
 "     (ADAM games read 1/2 from the ADAM keyboard: press F9 first.)\n"
 "End: swap the keyboard fire buttons.  Delete: swap joystick buttons.\n"
 "F1-F4: sound channels on/off.  F5: sound on/off.\n"
 "F11 / F12: volume down / up.  Ctrl+F12: pause.  Ctrl+F11: pause, blank.\n"
 "Alt+F12: reset.  Alt+F11: reset with the cartridge lever.\n"
 "F7: snapshot.  F8: screen shot.  F10: quit.\n\n"
 "ADAM keyboard mode: End = STORE/GET, Page Up = CLEAR,\n"
 "Page Down = PRINT, keypad 5 = HOME.";

/****************************************************************************/
/** CVOS link settings (LinkPort.c), a dialog built in memory              **/
/****************************************************************************/
#define LD_OFF    101                   /* radio buttons, in this order    */
#define LD_WAIT   102
#define LD_JOIN   103
#define LD_LOOP   104
#define LD_ADDR   110
#define LD_PORT   111
#define LD_DEFPORT "4711"

static WORD *DlgText (WORD *p,const char *s)
{
 while ((*p++=(WORD)(unsigned char)*s++)!=0) ;
 return p;
}

/* atom: 0x80 button, 0x81 edit, 0x82 static */
static WORD *DlgItem (WORD *p,WORD *count,int atom,DWORD style,int id,
                      int x,int y,int cx,int cy,const char *text)
{
 DLGITEMTEMPLATE *it;
 p=(WORD *)(((ULONG_PTR)p+3)&~(ULONG_PTR)3);
 it=(DLGITEMTEMPLATE *)p;
 it->style=style|WS_CHILD|WS_VISIBLE; it->dwExtendedStyle=0;
 it->x=(short)x; it->y=(short)y; it->cx=(short)cx; it->cy=(short)cy;
 it->id=(WORD)id;
 p=(WORD *)(it+1);
 *p++=0xFFFF; *p++=(WORD)atom;
 p=DlgText (p,text);
 *p++=0;
 ++*count;
 return p;
}

static INT_PTR CALLBACK LinkProc (HWND d,UINT msg,WPARAM w,LPARAM l)
{
 (void)l;
 if (msg==WM_INITDIALOG)
 {
  char host[MAXV],port[16],info[512],state[200];
  const char *v=Get ("link"),*colon;
  int mode=LD_OFF;
  host[0]='\0';
  strcpy (port,LD_DEFPORT);
  if (v && !strcmp (v,"loop")) mode=LD_LOOP;
  else if (v && (colon=strrchr (v,':'))!=NULL)
  {
   Copy (host,v);
   host[colon-v]='\0';
   strncpy (port,colon+1,sizeof(port)-1);
   port[sizeof(port)-1]='\0';
   if (!strcmp (host,"listen")) { mode=LD_WAIT; host[0]='\0'; }
   else mode=LD_JOIN;
  }
  CheckRadioButton (d,LD_OFF,LD_LOOP,mode);
  SetDlgItemTextA (d,LD_ADDR,host);
  SetDlgItemTextA (d,LD_PORT,port);
  LinkPort_LocalAddresses (info,sizeof(info));
  SetDlgItemTextA (d,120,info[0]? info:"(none found)");
  LinkPort_Status (state,sizeof(state));
  SetDlgItemTextA (d,121,state);
  return TRUE;
 }
 if (msg==WM_COMMAND && LOWORD (w)==IDCANCEL) { EndDialog (d,0); return TRUE; }
 if (msg==WM_COMMAND && LOWORD (w)==IDOK)
 {
  char host[200],spec[240];
  BOOL ok;
  UINT port=GetDlgItemInt (d,LD_PORT,&ok,FALSE);
  GetDlgItemTextA (d,LD_ADDR,host,120);
  if ((IsDlgButtonChecked (d,LD_WAIT) || IsDlgButtonChecked (d,LD_JOIN))
      && (!ok || port<1 || port>65535))
  {
   MessageBoxA (d,"The port is a number from 1 to 65535.","ADAMEm",MB_ICONWARNING);
   return TRUE;
  }
  if (IsDlgButtonChecked (d,LD_JOIN) && (!host[0] || strpbrk (host," \t\":/")))
  {
   MessageBoxA (d,"Type the other PC's address, for example 192.168.1.20\n"
                "(no spaces, no port).","ADAMEm",MB_ICONWARNING);
   return TRUE;
  }
  if (IsDlgButtonChecked (d,LD_WAIT))      sprintf (spec,"listen:%u",port);
  else if (IsDlgButtonChecked (d,LD_JOIN)) sprintf (spec,"%s:%u",host,port);
  else if (IsDlgButtonChecked (d,LD_LOOP)) strcpy (spec,"loop");
  else strcpy (spec,"off");
  LinkPort_Set (spec);                 /* at once: no restart needed       */
  Put ("link",strcmp (spec,"off")? spec:NULL);
  SaveCfg ();
  EndDialog (d,1);
  return TRUE;
 }
 return FALSE;
}

static void LinkDialog (void)
{
 static DWORD buf[1024];                 /* DWORD aligned                   */
 DLGTEMPLATE *t=(DLGTEMPLATE *)buf;
 WORD *p,n=0;
 memset (buf,0,sizeof(buf));
 t->style=DS_MODALFRAME|DS_CENTER|DS_SETFONT|WS_POPUP|WS_CAPTION|WS_SYSMENU;
 t->cx=260; t->cy=178;
 p=(WORD *)(t+1);
 *p++=0; *p++=0;                         /* no menu, the usual class        */
 p=DlgText (p,"CVOS link to another PC");
 *p++=9;
 p=DlgText (p,"Segoe UI");
#define BTN(st,id,x,y,cx,s) p=DlgItem (p,&n,0x80,st,id,x,y,cx,12,s)
#define TXT(id,x,y,cx,cy,s) p=DlgItem (p,&n,0x82,SS_LEFT,id,x,y,cx,cy,s)
 BTN (BS_AUTORADIOBUTTON|WS_GROUP|WS_TABSTOP,LD_OFF,8,6,240,"&Off");
 BTN (BS_AUTORADIOBUTTON,LD_WAIT,8,20,240,"&Wait for the other PC to connect to me");
 BTN (BS_AUTORADIOBUTTON,LD_JOIN,8,34,240,"&Connect to the other PC");
 BTN (BS_AUTORADIOBUTTON,LD_LOOP,8,48,240,"&Loopback plug (for NETTEST, one PC)");
 TXT (-1,8,68,70,10,"Other PC's &address:");
 p=DlgItem (p,&n,0x81,ES_AUTOHSCROLL|WS_BORDER|WS_TABSTOP|WS_GROUP,LD_ADDR,82,66,170,13,"");
 TXT (-1,8,85,70,10,"&Port (both PCs):");
 p=DlgItem (p,&n,0x81,ES_NUMBER|WS_BORDER|WS_TABSTOP,LD_PORT,82,83,44,13,"");
 TXT (-1,8,104,70,10,"This PC's address:");
 TXT (120,82,104,170,20,"");
 TXT (-1,8,128,70,10,"Status:");
 TXT (121,82,128,170,20,"");
 BTN (BS_DEFPUSHBUTTON|WS_TABSTOP,IDOK,148,158,50,"OK");
 BTN (BS_PUSHBUTTON|WS_TABSTOP,IDCANCEL,202,158,50,"Cancel");
#undef BTN
#undef TXT
 t->cdit=n;
 DialogBoxIndirectParamA (GetModuleHandleA (NULL),t,Wnd,LinkProc,0);
}

static void Action (const char *what)
{
 if (!strcmp (what,"reset")) ResetColeco (0);
 else if (!strcmp (what,"link")) LinkDialog ();
 else if (!strcmp (what,"lever")) ResetColeco (1);
 else if (!strcmp (what,"snapshot")) RequestSnapshot ();
 else if (!strcmp (what,"loadsnap"))
 {
  char f[MAXV];
  if (PickFile (f,"Load snapshot",F_SNAP,0))
  {
   Copy (OneShot,f);
   SaveCfg ();
   Restart=1; Z80_Running=0;
  }
 }
 else if (!strcmp (what,"modem"))
 {
  char t[400];
  Modem_Set (!ModemEnabled);
  sprintf (t,"%s\n\nThe modem is an 8251-style serial port at ports 5EH (data) and 5FH (control/status).\n"
           "In your terminal program use AT commands:\n  ATDT bbs.example.com:23\n  ATH (hang up), +++ (back to commands), ATO (online)\n\n"
           "Phone numbers can be listed in modem.txt next to the exe, one per line:  5551234=host:port",
           ModemEnabled? "Modem ON":"Modem OFF");
  MessageBoxA (Wnd,t,"ADAMEm modem",MB_ICONINFORMATION);
 }
 else if (!strcmp (what,"pdf"))
 {
  char f[MAXV];
  if (Pdf_Active ()) { Pdf_Stop (); MessageBoxA (Wnd,"PDF printer stopped. The file is complete.","ADAMEm",MB_ICONINFORMATION); }
  else if (PickFile (f,"Write printer output to PDF","PDF files (*.pdf)\0*.pdf\0",1))
  {
   if (!strchr (strrchr (f,'\\')? strrchr (f,'\\'):f,'.')) strcat (f,".pdf");
   Pdf_Start (f);
  }
 }
 else if (!strcmp (what,"wav"))
 {
  char f[MAXV];
  if (Wav_Active ()) { Wav_Stop (); MessageBoxA (Wnd,"Recording stopped.","ADAMEm",MB_ICONINFORMATION); }
  else if (PickFile (f,"Record sound to WAV","WAV files (*.wav)\0*.wav\0",1))
  {
   if (!strchr (strrchr (f,'\\')? strrchr (f,'\\'):f,'.')) strcat (f,".wav");
   if (!Wav_Start (f,44100)) MessageBoxA (Wnd,"Could not create the file.","ADAMEm",MB_ICONWARNING);
  }
 }
 else if (!strncmp (what,"type_",5))
 {
  char f[MAXV];
  if (PickFile (f,"Type this text file","Text files (*.txt)\0*.txt\0All files\0*.*\0",0))
   if (!TypeFile_Start (f,!strcmp (what,"type_slow")? -6:!strcmp (what,"type_normal")? -2:1))
    MessageBoxA (Wnd,"Could not read that file (empty or over 1 MB).","ADAMEm",MB_ICONWARNING);
 }
 else if (!strcmp (what,"dumpmem") || !strcmp (what,"dumpvram"))
 {
  char f[MAXV]; int mem=!strcmp (what,"dumpmem");
  if (PickFile (f,mem? "Save CPU memory":"Save video memory","Binary files (*.bin)\0*.bin\0",1))
  {
   if (!strchr (strrchr (f,'\\')? strrchr (f,'\\'):f,'.')) strcat (f,".bin");
   if (!(mem? Dump_Memory (f):Dump_VRAM (f))) MessageBoxA (Wnd,"Could not write the file.","ADAMEm",MB_ICONWARNING);
  }
 }
 else if (!strcmp (what,"newdisk") || !strcmp (what,"newtape"))
 {
  char f[MAXV]; int disk=!strcmp (what,"newdisk");
  if (PickFile (f,disk? "Create blank disk image":"Create blank tape image",
                disk? "Disk images (*.dsk)\0*.dsk\0":"Tape images (*.ddp)\0*.ddp\0",1))
  {
   if (!strchr (strrchr (f,'\\')? strrchr (f,'\\'):f,'.')) strcat (f,disk? ".dsk":".ddp");
   if (!(disk? Blank_Disk (f):Blank_Tape (f))) MessageBoxA (Wnd,"Could not create the file.","ADAMEm",MB_ICONWARNING);
   else MessageBoxA (Wnd,"Created. It is empty (unformatted): insert it from the Storage menu\nand format it from the ADAM (SmartWriter or CP/M format command).","ADAMEm",MB_ICONINFORMATION);
  }
 }
 else if (!strcmp (what,"restart")) { SaveCfg (); Restart=1; Z80_Running=0; }
 else if (!strcmp (what,"exit")) Z80_Running=0;
 else if (!strcmp (what,"editcfg"))
 {
  SaveCfg ();
  ShellExecuteA (Wnd,"open","notepad.exe",CfgPath,NULL,SW_SHOWNORMAL);
  MessageBoxA (Wnd,"Edit the options, save the file, then use\n"
               "Options > Restart to apply them.\n\n"
               "One option per line, for example:  -cheat 12345678\n"
               "Put paths with spaces in double quotes.",
               "ADAMEm options file",MB_ICONINFORMATION);
 }
 else if (!strcmp (what,"defaults"))
 {
  if (MessageBoxA (Wnd,"Forget all settings (keep the inserted media)\n"
                   "and restart with the defaults?","ADAMEm",
                   MB_YESNO|MB_ICONQUESTION)==IDYES)
  {
   NSet=0; FujiNet=0; Adam=1;
   SaveCfg ();
   Restart=1; Z80_Running=0;
  }
 }
 else if (!strcmp (what,"keys"))
  MessageBoxA (Wnd,KeysText,"ADAMEm keys",MB_ICONINFORMATION);
 else if (!strcmp (what,"doc"))
  ShellExecuteA (Wnd,"open",DocPath,NULL,NULL,SW_SHOWNORMAL);
 else if (!strcmp (what,"fullscreen"))
  setFullScreen (!getFullScreen ());
 else if (!strcmp (what,"about"))
  MessageBoxA (Wnd,"ADAMEm SDL - Coleco ADAM and ColecoVision emulator\n\n"
               "Original ADAMEm by Marcel de Kogel; SDL port by Geoff Oltmans.\n"
               "Not for commercial distribution.\n\n"
               "Settings: adamemw.cfg next to adamemw.exe.\n"
               "Messages: adamemw.log next to adamemw.exe.",
               "About ADAMEm",MB_ICONINFORMATION);
}

/* A cartridge goes in or out of the running machine; a restart only */
/* when a per-cartridge options file is involved.                     */
static void ChangeCart (void)
{
 SaveCfg ();
 if (!ADAMEm_ChangeCart (Cart[0]? Cart:NULL))
 {
  Restart=1;
  Z80_Running=0;
 }
}

static void Command (UINT id)
{
 int i;
 Item *it=NULL;
 char f[MAXV];
 for (i=0;i<NItems;++i) if (Items[i].id==id) { it=&Items[i]; break; }
 if (!it) return;
 switch (it->kind)
 {
  case K_RADIO:
   Put (it->opt,it->val);
   Changed (it->when,it->opt);
   break;
  case K_BITS:
  {
   char b[16];
   sprintf (b,"%d",BitsValue (it)^atoi (it->val));
   Put (it->opt,b);
   Changed (it->when,it->opt);
   break;
  }
  case K_FILE:
  case K_SAVEFILE:
   if (!PickFile (f,"Choose a file",it->val,it->kind==K_SAVEFILE)) return;
   Put (it->opt,f);
   Changed (it->when,it->opt);
   break;
  case K_NOFILE:
   Put (it->opt,NULL);
   Changed (it->when,it->opt);
   break;
  case K_MACHINE:
   if (Adam==atoi (it->val)) return;
   Adam=atoi (it->val);
   AskRestart ();
   break;
  case K_FUJINET:
   FujiNet=atoi (it->val);
   AskRestart ();
   break;
  case K_CART:
   if (!PickFile (f,"Open cartridge",F_CART,0)) return;
   Copy (Cart,f);
   ChangeCart ();
   break;
  case K_CARTOUT:
   Cart[0]='\0';
   ChangeCart ();
   break;
  case K_DISK:
  case K_TAPE:
  {
   int n=atoi (it->val),tape=it->kind==K_TAPE;
   if (!PickFile (f,tape? "Insert tape":"Insert disk",tape? F_TAPE:F_DISK,0)) return;
   Copy (tape? Tape[n]:Disk[n],f);
   InsertDisk (n,tape);
   break;
  }
  case K_DISKOUT: Disk[atoi (it->val)][0]='\0'; InsertDisk (atoi (it->val),0); break;
  case K_TAPEOUT: Tape[atoi (it->val)][0]='\0'; InsertDisk (atoi (it->val),1); break;
  case K_ACTION:  Action (it->opt); break;
 }
 Refresh ();
}

/****************************************************************************/
/** Building the menus                                                     **/
/****************************************************************************/
#define N(a) ((int)(sizeof(a)/sizeof(a[0])))

static void BuildMenus (void)
{
 HMENU m,s,t;
 int i;
 static char dl[4][24],tl[4][24];
 static const char *idx[4]={"0","1","2","3"};

 Bar=CreateMenu ();

 /* File */
 m=Sub (Bar,"&File");
 AddItem (m,"&Open cartridge...",K_CART,NULL,NULL,0,AT_RESTART);
 AddItem (m,"&Remove cartridge",K_CARTOUT,NULL,NULL,0,AT_RESTART);
 Sep (m);
 AddItem (m,"&Save snapshot\tF7",K_ACTION,"snapshot",NULL,0,AT_ONCE);
 AddItem (m,"&Load snapshot...",K_ACTION,"loadsnap",NULL,0,AT_RESTART);
 s=Sub (m,"&Automatic snapshots");
 { static const char *l[]={"Off","Load at start, save at exit"},*v[]={"0","1"};
   Radio (s,"autosnap",l,v,N(l),0,AT_RESTART); }
 Sep (m);
 AddItem (m,"E&xit\tF10",K_ACTION,"exit",NULL,0,AT_ONCE);

 /* Machine */
 m=Sub (Bar,"&Machine");
 AddItem (m,"Coleco &ADAM",K_MACHINE,NULL,"1",0,AT_RESTART);
 AddItem (m,"&ColecoVision",K_MACHINE,NULL,"0",0,AT_RESTART);
 Sep (m);
 AddItem (m,"&Reset\tAlt+F12",K_ACTION,"reset",NULL,0,AT_ONCE);
 AddItem (m,"Reset with the cartridge &lever\tAlt+F11",K_ACTION,"lever",NULL,0,AT_ONCE);
 Sep (m);
 s=Sub (m,"CPU &speed");
 { static const char *l[]={"50%","100% (real speed)","150%","200%","300%","400%"},
                     *v[]={"50","100","150","200","300","400"};
   Radio (s,"cpuspeed",l,v,N(l),1,AT_RESTART); }
 s=Sub (m,"&Video frequency");
 { static const char *l[]={"60 Hz (NTSC)","50 Hz (PAL)"},*v[]={"60","50"};
   Radio (s,"ifreq",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"S&ync");
 { static const char *l[]={"Real time","As fast as possible"},*v[]={"1","0"};
   Radio (s,"sync",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"ADAM &memory expander");
 { static const char *l[]={"None","64K","128K","256K","512K","1 MB","2 MB"},
                     *v[]={"0","1","2","4","8","16","32"};
   Radio (s,"ram",l,v,N(l),1,AT_RESTART); }
 s=Sub (m,"R&OM images");
 AddItem (s,"ColecoVision BIOS (OS7)...",K_FILE,"os7",F_ROM,0,AT_RESTART);
 AddItem (s,"Built-in / OS7.rom",K_NOFILE,"os7",NULL,0,AT_RESTART);
 Sep (s);
 AddItem (s,"ADAM EOS...",K_FILE,"eos",F_ROM,0,AT_RESTART);
 AddItem (s,"Built-in / EOS.rom",K_NOFILE,"eos",NULL,0,AT_RESTART);
 Sep (s);
 AddItem (s,"ADAM SmartWriter (WP)...",K_FILE,"wp",F_ROM,0,AT_RESTART);
 AddItem (s,"Built-in / WP.rom",K_NOFILE,"wp",NULL,0,AT_RESTART);
 Sep (s);
 AddItem (s,"ADAM expansion boot ROM...",K_FILE,"exprom",F_ROM,0,AT_RESTART);
 AddItem (s,"No expansion boot ROM",K_NOFILE,"exprom",NULL,0,AT_RESTART);
 AddItem (m,"&Cheats and other options...",K_ACTION,"editcfg",NULL,0,AT_ONCE);

 /* Storage */
 m=Sub (Bar,"&Storage");
 for (i=0;i<4;++i)
 {
  sprintf (dl[i],"Disk drive &%d",i+1);
  t=Sub (m,dl[i]);
  AddItem (t,"Insert disk...",K_DISK,NULL,idx[i],0,AT_ONCE);
  AddItem (t,"Eject",K_DISKOUT,NULL,idx[i],0,AT_ONCE);
 }
 Sep (m);
 for (i=0;i<4;++i)
 {
  sprintf (tl[i],"&Tape drive %d",i+1);
  t=Sub (m,tl[i]);
  AddItem (t,"Insert tape...",K_TAPE,NULL,idx[i],0,AT_ONCE);
  AddItem (t,"Eject",K_TAPEOUT,NULL,idx[i],0,AT_ONCE);
 }
 Sep (m);
 s=Sub (m,"Disk &speed");
 { static const char *l[]={"Fast (10 ms/block)","25 ms/block","50 ms/block",
                           "100 ms/block (real)","200 ms/block"},
                     *v[]={"10","25","50","100","200"};
   Radio (s,"diskspeed",l,v,N(l),3,AT_RESTART); }
 s=Sub (m,"Tape s&peed");
 { static const char *l[]={"Fast (10 ms/block)","25 ms/block","50 ms/block",
                           "100 ms/block (real)","200 ms/block"},
                     *v[]={"10","25","50","100","200"};
   Radio (s,"tapespeed",l,v,N(l),3,AT_RESTART); }
 Sep (m);
 s=Sub (m,"IDE hard disk &A (PowerMate)");
 AddItem (s,"Choose image...",K_FILE,"idehda",F_IMG,0,AT_RESTART);
 AddItem (s,"Default (hd_ide1.img)",K_NOFILE,"idehda",NULL,0,AT_RESTART);
 s=Sub (m,"IDE hard disk &B");
 AddItem (s,"Choose image...",K_FILE,"idehdb",F_IMG,0,AT_RESTART);
 AddItem (s,"Default (hd_ide2.img)",K_NOFILE,"idehdb",NULL,0,AT_RESTART);

 /* Hardware */
 m=Sub (Bar,"&Hardware");
 s=Sub (m,"&Super Game Module");
 { static const char *l[]={"Off","On (ADAM: sound chip only)","Auto: on for ColecoVision"},
                     *v[]={"0","1","-1"};
   Radio (s,"sgm",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"&FujiNet for the ADAM (AdamNet over IP)");
 AddItem (s,"Off",K_FUJINET,NULL,"0",0,AT_RESTART);
 AddItem (s,"On (fujinet-pc connects to this computer)",K_FUJINET,NULL,"1",0,AT_RESTART);
 s=Sub (m,"FujiNet &ColecoVision cartridge");
 { static const char *l[]={"fujinet-pc (127.0.0.1:9995)","FujiNet Go (127.0.0.1:11502)","Off"},
                     *v[]={"127.0.0.1:9995","127.0.0.1:11502","off"};
   Radio (s,"fujicart",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"S&peech synthesizer module (SP0256)");
 { static const char *l[]={"Off","Lundy (ports 43H-45H)","EVE SS-CC (ports 48H-4BH)"},
                     *v[]={"0","1","2"};
   Radio (s,"speech",l,v,N(l),0,AT_RESTART); }
 AddItem (s,"SP0256-AL2 ROM file...",K_FILE,"speechrom",F_ROM,0,AT_RESTART);
 s=Sub (m,"&Controller expansion");
 { static const char *l[]={"None","Roller controller (mouse)",
                           "Roller controller (analogue joystick)",
                           "Driving module (analogue joystick)",
                           "Driving module (mouse)",
                           "Speed roller, both ports (mouse)",
                           "Speed roller, port 1 (mouse)",
                           "Speed roller, port 2 (mouse)"},
                     *v[]={"0","1","2","3","4","5","6","7"};
   Radio (s,"expansion",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"&Printer");
 { static const char *l[]={"ADAM printer","Generic / text only","IBM Graphics","Qume SPRINT 11"},
                     *v[]={"0","1","2","3"};
   Radio (s,"printertype",l,v,N(l),1,AT_RESTART); }
 Sep (s);
 AddItem (s,"Print to file...",K_SAVEFILE,"printer",F_TEXT,0,AT_RESTART);
 AddItem (s,"Print to the log window",K_NOFILE,"printer",NULL,0,AT_RESTART);
 s=Sub (m,"Parallel &port");
 AddItem (s,"Log to file...",K_SAVEFILE,"lpt",F_TEXT,0,AT_RESTART);
 AddItem (s,"Log to the log window",K_NOFILE,"lpt",NULL,0,AT_RESTART);
 Sep (m);
 AddItem (m,"CVOS link to &another PC...",K_ACTION,"link",NULL,0,AT_ONCE);
 Info (m,"Modem: see the Tools menu (Telnet, AT commands)");
 Info (m,"MIDIMite: detected only, enough to start SEQuel");

 /* Video */
 m=Sub (Bar,"&Video");
 AddItem (m,"&Full screen\tAlt+Enter",K_ACTION,"fullscreen",NULL,0,AT_ONCE);
 s=Sub (m,"Video &chip");
 { static const char *l[]={"TMS9918A, line by line","F18A","TMS9918A, classic whole-frame"},
                     *v[]={"tms9918","f18a","classic"};
   Radio (s,"vdp",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"TMS9918A &VRAM timing");
 { static const char *l[]={"Off: no write is ever lost","On: too-fast writes are lost, as on hardware"},
                     *v[]={"0","1"};
   Radio (s,"vramtiming",l,v,N(l),0,AT_ONCE); }
 s=Sub (m,"&Graphics II pattern mask");
 { static const char *l[]={"As on hardware: register 3 also masks the patterns","Off: register 3 masks the colours only"},
                     *v[]={"1","0"};
   Radio (s,"g2mask",l,v,N(l),0,AT_ONCE); }
 s=Sub (m,"Video &timing");
 { static const char *l[]={"Automatic: by video chip","Stock TMS9918A: 228 cycles a line, 262 lines",
                           "F18A V1.9: 227.37 cycles a line, 262.5 lines","F18A V1.8 or older: 229.09 cycles a line, 262.5 lines",
                           "PICO9918 (VGA): 227.50 cycles a line, 262.5 lines (lengths only)",
                           "Old: one frame is 1/60 s"},
                     *v[]={"auto","stock","f18a","f18a18","pico9918","legacy"};
   Radio (s,"vtiming",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"&Window size");
 { static const char *l[]={"256x212","512x212","512x424","1280x720","1920x1080"},
                     *v[]={"0","1","2","3","4"};
   Radio (s,"video",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"&Filter");
 { static const char *l[]={"None","NTSC composite"},*v[]={"0","1"};
   Radio (s,"composite",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"CRT p&ersistence");
 { static const char *l[]={"Off","25 %","50 %: alternating pictures mix evenly","75 %: long trails"},
                     *v[]={"0","25","50","75"};
   Radio (s,"persistence",l,v,N(l),0,AT_ONCE); }
 Sep (s);
 { static const char *l[]={"Mix with the previous frame (steady colours)","Decay, like phosphor (longer trails)"},
                     *v[]={"avg","decay"};
   Radio (s,"persistmode",l,v,N(l),0,AT_ONCE); }
 s=Sub (m,"&Palette");
 { static const char *l[]={"Original","V9938","Original, black and white","V9938, black and white"},
                     *v[]={"0","1","2","3"};
   Radio (s,"palette",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"&Sprites (classic drawing)");
 { static const char *l[]={"Show all sprites","At most 4 per row, as on hardware"},*v[]={"0","1"};
   Radio (s,"sprite",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"Screen &updates");
 { static const char *l[]={"Every frame","Every 2nd frame","Every 3rd frame","Every 4th frame"},
                     *v[]={"1","2","3","4"};
   Radio (s,"uperiod",l,v,N(l),2,AT_RESTART); }
 s=Sub (m,"&TDOS display");
 { static const char *l[]={"40 columns","80 columns"},*v[]={"0","1"};
   Radio (s,"tdos",l,v,N(l),0,AT_RESTART); }

 /* Sound */
 m=Sub (Bar,"S&ound");
 s=Sub (m,"&Sound");
 { static const char *l[]={"On","Off"},*v[]={"255","0"};
   Radio (s,"sound",l,v,N(l),0,AT_RESTART); }
 s=Sub (m,"Start-up &volume\t(F11/F12 while playing)");
 { static const char *l[]={"0 (silent)","3","5","8","10","12","15 (maximum)"},
                     *v[]={"0","3","5","8","10","12","15"};
   Radio (s,"volume",l,v,N(l),4,AT_RESTART); }
 s=Sub (m,"&Quality");
 { static const char *l[]={"1 (lowest)","2","3","4","5 (highest)"},*v[]={"1","2","3","4","5"};
   Radio (s,"soundquality",l,v,N(l),2,AT_RESTART); }
 s=Sub (m,"&Record sound log");
 AddItem (s,"To file...",K_SAVEFILE,"soundtrack",F_ANY,0,AT_RESTART);
 AddItem (s,"Off",K_NOFILE,"soundtrack",NULL,0,AT_RESTART);

 /* Controls */
 m=Sub (Bar,"&Controls");
 s=Sub (m,"&Joystick");
 { static const char *l[]={"No joystick","Joystick","Joystick on port 2","Joystick on port 1"},
                     *v[]={"0","1","2","3"};
   Radio (s,"joystick",l,v,N(l),1,AT_RESTART); }
 s=Sub (m,"&Swap fire buttons");
 AddItem (s,"Joystick\tDelete",K_BITS,"swapbuttons","1",0,AT_ONCE);
 AddItem (s,"Keyboard\tEnd",K_BITS,"swapbuttons","2",0,AT_ONCE);
 AddItem (s,"Mouse\tPage Down",K_BITS,"swapbuttons","4",0,AT_ONCE);
 s=Sub (m,"&Keypad");
 { static const char *l[]={"Normal","Reversed"},*v[]={"0","1"};
   Radio (s,"keypad",l,v,N(l),0,AT_ONCE); }
 s=Sub (m,"Mouse/joystick s&ensitivity");
 { static const char *l[]={"Very high (50)","High (100)","Normal (200)","Low (400)","Very low (800)"},
                     *v[]={"50","100","200","400","800"};
   Radio (s,"sensitivity",l,v,N(l),2,AT_RESTART); }
 s=Sub (m,"Joystick &calibration");
 { static const char *l[]={"Automatic","Force at start"},*v[]={"0","1"};
   Radio (s,"calibrate",l,v,N(l),0,AT_RESTART); }
 AddItem (m,"Key &mapping (-keys)...",K_ACTION,"editcfg",NULL,0,AT_ONCE);

 /* Options */
 m=Sub (Bar,"O&ptions");
 AddItem (m,"&Restart now",K_ACTION,"restart",NULL,0,AT_ONCE);
 AddItem (m,"&Edit the options file...",K_ACTION,"editcfg",NULL,0,AT_ONCE);
 AddItem (m,"Reset all settings to &defaults",K_ACTION,"defaults",NULL,0,AT_RESTART);
 s=Sub (m,"Log &messages (adamemw.log)");
 AddItem (s,"Start-up",K_BITS,"verbose","1",1,AT_RESTART);
 AddItem (s,"Video chip",K_BITS,"verbose","2",1,AT_RESTART);
 AddItem (s,"Memory mapper",K_BITS,"verbose","4",1,AT_RESTART);
 AddItem (s,"Disk and tape",K_BITS,"verbose","8",1,AT_RESTART);
 AddItem (s,"PCB operations",K_BITS,"verbose","16",1,AT_RESTART);
 AddItem (s,"Ports, memory writes, SDL events",K_BITS,"verbose","32",1,AT_RESTART);


 /* Tools */
 m=Sub (Bar,"&Tools");
 AddItem (m,"&Modem on/off (Telnet, AT commands)",K_ACTION,"modem",NULL,0,AT_ONCE);
 AddItem (m,"&PDF printer: start/stop...",K_ACTION,"pdf",NULL,0,AT_ONCE);
 AddItem (m,"&Record sound to WAV: start/stop...",K_ACTION,"wav",NULL,0,AT_ONCE);
 Sep (m);
 s=Sub (m,"&Type a text file");
 AddItem (s,"Slow (10 characters/second)...",K_ACTION,"type_slow",NULL,0,AT_ONCE);
 AddItem (s,"Normal (30 characters/second)...",K_ACTION,"type_normal",NULL,0,AT_ONCE);
 AddItem (s,"Fast (60 characters/second)...",K_ACTION,"type_fast",NULL,0,AT_ONCE);
 Sep (m);
 AddItem (m,"Dump &CPU memory (64K)...",K_ACTION,"dumpmem",NULL,0,AT_ONCE);
 AddItem (m,"Dump &video memory (16K)...",K_ACTION,"dumpvram",NULL,0,AT_ONCE);
 Sep (m);
 AddItem (m,"New blank &disk image...",K_ACTION,"newdisk",NULL,0,AT_ONCE);
 AddItem (m,"New blank &tape image...",K_ACTION,"newtape",NULL,0,AT_ONCE);

 /* Help */
 m=Sub (Bar,"&Help");
 AddItem (m,"&Keys",K_ACTION,"keys",NULL,0,AT_ONCE);
 AddItem (m,"&Documentation (adamem.txt)",K_ACTION,"doc",NULL,0,AT_ONCE);
 AddItem (m,"&About",K_ACTION,"about",NULL,0,AT_ONCE);
}

/****************************************************************************/
/** Window                                                                 **/
/****************************************************************************/
/* Picture size w x h, with the menu bar above it */
void WinGUI_Resize (SDL_Window *win,int w,int h)
{
 RECT r;
 if (!Wnd) { SDL_SetWindowSize (win,w,h); return; }
 r.left=0; r.top=0; r.right=w; r.bottom=h;
 AdjustWindowRectEx (&r,(DWORD)GetWindowLongA (Wnd,GWL_STYLE),TRUE,
                     (DWORD)GetWindowLongA (Wnd,GWL_EXSTYLE));
 SetWindowPos (Wnd,NULL,0,0,r.right-r.left,r.bottom-r.top,
               SWP_NOMOVE|SWP_NOZORDER);
 SDL_SetWindowSize (win,w,h);
}

/* Full screen: a window keeps its menu bar when SDL makes it full screen, which
   shrinks the picture and leaves the bar on screen, so take the bar off while
   the window is full screen and put it back afterwards. */
static int FsW,FsH;

void WinGUI_FullscreenBegin (SDL_Window *win)
{
 if (!Wnd) return;
 SDL_GetWindowSize (win,&FsW,&FsH);    /* the picture, without the bar    */
 SetMenu (Wnd,NULL);
}

void WinGUI_FullscreenEnd (SDL_Window *win)
{
 if (!Wnd) return;
 SetMenu (Wnd,Bar);
 if (FsW>0 && FsH>0) WinGUI_Resize (win,FsW,FsH);
}

void WinGUI_Attach (SDL_Window *win)
{
 SDL_SysWMinfo info;
 int w,h;
 char *p;

 GetModuleFileNameA (NULL,ExePath,sizeof(ExePath));
 strcpy (CfgPath,ExePath);
 p=strrchr (CfgPath,'.');
 if (p) strcpy (p,".cfg"); else strcat (CfgPath,".cfg");
 strcpy (DocPath,ExePath);
 p=strrchr (DocPath,'\\');
 if (p) strcpy (p+1,"adamem.txt");

 SDL_VERSION (&info.version);
 if (!SDL_GetWindowWMInfo (win,&info)) return;
 Wnd=info.info.win.window;

 BuildMenus ();
 SDL_GetWindowSize (win,&w,&h);
 SetMenu (Wnd,Bar);
 WinGUI_Resize (win,w,h);             /* keep the picture's size         */
 SDL_EventState (SDL_SYSWMEVENT,SDL_ENABLE);
 Refresh ();
 SaveCfg ();                            /* the options file now exists     */
}

void WinGUI_Event (const SDL_Event *ev)
{
 if (ev->type==SDL_SYSWMEVENT)
 {
  const SDL_SysWMmsg *m=ev->syswm.msg;
  if (m && m->msg.win.msg==WM_COMMAND && HIWORD (m->msg.win.wParam)==0)
   Command (LOWORD (m->msg.win.wParam));
 }
 else if (ev->type==SDL_DROPFILE && ev->drop.file)
 {
  const char *f=ev->drop.file;
  int i;
  if (Ends (f,".dsk") || Ends (f,".dsk.gz"))
  {
   for (i=0;i<4 && Disk[i][0];++i);
   if (i==4) i=0;
   Copy (Disk[i],f);
   InsertDisk (i,0);
  }
  else if (Ends (f,".ddp") || Ends (f,".ddp.gz"))
  {
   for (i=0;i<4 && Tape[i][0];++i);
   if (i==4) i=0;
   Copy (Tape[i],f);
   InsertDisk (i,1);
  }
  else                                  /* a cartridge                     */
  {
   Copy (Cart,f);
   ChangeCart ();
  }
  SDL_free (ev->drop.file);
  Refresh ();
 }
}

/* No console window: messages go to adamemw.log next to the program */
void WinGUI_OpenLog (void)
{
 char log[MAX_PATH],*p;
 GetModuleFileNameA (NULL,log,sizeof(log));
 p=strrchr (log,'.');
 if (p) strcpy (p,".log"); else strcat (log,".log");
 freopen (log,"w",stdout);
 setvbuf (stdout,NULL,_IONBF,0);
}

/* Was a new machine asked for? With snap, the request is taken: snap */
/* gets the snapshot to load in it, or NULL.                          */
int WinGUI_Restarting (const char **snap)
{
 static char taken[MAXV];
 int r=Restart;
 if (snap)
 {
  *snap=NULL;
  if (r && OneShot[0])
  {
   Copy (taken,OneShot);
   *snap=taken;
  }
  OneShot[0]='\0';
  Restart=0;
  if (r) Refresh ();
 }
 return r;
}

#endif /* WIN_GUI */
