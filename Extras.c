/** ADAMEm: Coleco ADAM emulator ********************************************/
/**                                                                        **/
/**                                Extras.c                                **/
/**                                                                        **/
/** Telnet AT-command modem, PDF printer, WAV recording, memory dumps,     **/
/** typing a text file, blank media. See Extras.h.                         **/
/****************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#ifdef _WIN32
# include <winsock2.h>
# include <ws2tcpip.h>
# define SOCK_ERR_WOULDBLOCK (WSAGetLastError ()==WSAEWOULDBLOCK || WSAGetLastError ()==WSAEINPROGRESS)
typedef SOCKET sock_t;
#else
# include <sys/types.h>
# include <sys/socket.h>
# include <sys/select.h>
# include <netdb.h>
# include <unistd.h>
# include <fcntl.h>
# include <errno.h>
# define SOCK_ERR_WOULDBLOCK (errno==EINPROGRESS || errno==EWOULDBLOCK)
typedef int sock_t;
# define INVALID_SOCKET (-1)
# define closesocket close
#endif

#include "Extras.h"
#include "Modem.h"
#include "Coleco.h"
#include "Z80.h"

extern unsigned Z80_RDMEM (dword a);
extern int PeekMode;                      /* Coleco.c: no bank side effects */
extern void AddToKeyboardBuffer (byte ch);

/****************************************************************************/
/** ADAM modem ports 5EH/5FH: 8251-style USART in front of the modem engine **/
/****************************************************************************/
static int expect_mode=1;                 /* 8251: first write after reset is the mode */
static int cmdreg,modereg;

int ModemIn (int reg)
{
 if (!ModemEnabled) return -1;
 Modem_Poll ();
 if (reg==0) return Modem_Rx ();
 return 0x85|(Modem_RxReady ()? 0x02:0);   /* DSR, TxEMPTY, TxRDY, RxRDY */
}

void ModemOut (int reg,int value)
{
 if (!ModemEnabled) return;
 if (reg==0) { Modem_Tx (value&255); return; }
 if (expect_mode) { modereg=value; expect_mode=0; return; }
 cmdreg=value;
 if (value&0x40) expect_mode=1;              /* internal reset */
}

/****************************************************************************/
/** PDF printer                                                            **/
/****************************************************************************/
#define PDF_COLS 96
#define PDF_ROWS 66
static FILE *pdf_dummy;
static char pdf_path[300];
static char **pdf_pages; static int pdf_npages;
static char pdf_cur[PDF_ROWS][PDF_COLS+1]; static int pdf_row,pdf_col,pdf_dirty,pdf_quiet,pdf_on,pdf_curused;

static void pdf_clear_cur (void) { int i; for (i=0;i<PDF_ROWS;++i) { memset (pdf_cur[i],' ',PDF_COLS); pdf_cur[i][PDF_COLS]=0; } pdf_row=pdf_col=0; pdf_curused=0; }

static char *pdf_page_text (void)
{
 /* PDF content stream for the current screen page */
 size_t cap=PDF_ROWS*(PDF_COLS*2+64)+256; char *s=(char *)malloc (cap),*o; int r,c,last=-1;
 if (!s) return NULL;
 o=s; o+=sprintf (o,"BT /F1 10 Tf 10.8 TL 36 752 Td\n");
 for (r=0;r<PDF_ROWS;++r) { int len=PDF_COLS; while (len>0 && pdf_cur[r][len-1]==' ') --len; if (len>0) last=r; }
 for (r=0;r<PDF_ROWS;++r)
 {
  int len=PDF_COLS; *o++='('; while (len>0 && pdf_cur[r][len-1]==' ') --len;
  for (c=0;c<len;++c) { char ch=pdf_cur[r][c]; if (ch=='('||ch==')'||ch=='\\') *o++='\\'; *o++=ch; }
  o+=sprintf (o,") '\n");
 }
 (void)last;
 o+=sprintf (o,"ET\n");
 return s;
}

static void pdf_write (void)
{
 FILE *f; long *off; int total,i,pg; char *cur; int npg;
 if (!pdf_on || !pdf_path[0]) return;
 f=fopen (pdf_path,"wb"); if (!f) return;
 npg=pdf_npages+((pdf_curused||pdf_npages==0)? 1:0);
 total=3+npg*2;
 off=(long *)calloc (total+2,sizeof(long));
 if (!off) { fclose (f); return; }
 fprintf (f,"%%PDF-1.4\n");
 off[1]=ftell (f); fprintf (f,"1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
 off[2]=ftell (f); fprintf (f,"2 0 obj\n<< /Type /Pages /Kids [");
 for (pg=0;pg<npg;++pg) fprintf (f,"%d 0 R ",4+pg*2);
 fprintf (f,"] /Count %d >>\nendobj\n",npg);
 off[3]=ftell (f); fprintf (f,"3 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Courier >>\nendobj\n");
 cur=pdf_curused||pdf_npages==0? pdf_page_text ():NULL;
 for (pg=0;pg<npg;++pg)
 {
  const char *txt=(pg<pdf_npages)? pdf_pages[pg]:cur; size_t len=txt? strlen (txt):0;
  off[4+pg*2]=ftell (f);
  fprintf (f,"%d 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 3 0 R >> >> /Contents %d 0 R >>\nendobj\n",4+pg*2,5+pg*2);
  off[5+pg*2]=ftell (f);
  fprintf (f,"%d 0 obj\n<< /Length %u >>\nstream\n",5+pg*2,(unsigned)len);
  if (txt) fwrite (txt,1,len,f);
  fprintf (f,"endstream\nendobj\n");
 }
 { long xr=ftell (f);
   fprintf (f,"xref\n0 %d\n0000000000 65535 f \n",total+1);
   for (i=1;i<=total;++i) fprintf (f,"%010ld 00000 n \n",off[i]);
   fprintf (f,"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",total+1,xr); }
 free (cur); free (off); fclose (f);
 pdf_dirty=0;
}

static void pdf_newpage (void)
{
 pdf_pages=(char **)realloc (pdf_pages,(pdf_npages+1)*sizeof(char *));
 pdf_pages[pdf_npages++]=pdf_page_text ();
 pdf_clear_cur ();
 pdf_dirty=1;
}

int Pdf_Start (const char *path)
{
if (pdf_on && path && !strcmp (path,pdf_path)) return 1;   /* already writing it */
 Pdf_Stop ();
 if (!path || !path[0]) return 1;
 strncpy (pdf_path,path,sizeof(pdf_path)-1); pdf_path[sizeof(pdf_path)-1]=0;
 pdf_on=1; pdf_npages=0; pdf_pages=NULL; pdf_clear_cur ();
 pdf_write ();
 return 1;
}
void Pdf_Stop (void)
{
 int i;
 if (!pdf_on) return;
 pdf_write ();
 for (i=0;i<pdf_npages;++i) free (pdf_pages[i]);
 free (pdf_pages); pdf_pages=NULL; pdf_npages=0; pdf_on=0; pdf_path[0]=0;
}
int Pdf_Active (void) { return pdf_on; }

void Pdf_Char (unsigned char c)
{
 if (!pdf_on) return;
 pdf_dirty=1; pdf_quiet=0;
 switch (c)
 {
  case 13: pdf_col=0; break;
  case 10: if (++pdf_row>=PDF_ROWS) pdf_newpage (); break;
  case 12: if (pdf_curused) pdf_newpage (); else pdf_clear_cur (); break;
  case 9:  pdf_col=(pdf_col+8)&~7; if (pdf_col>=PDF_COLS) pdf_col=PDF_COLS-1; break;
  case 8:  if (pdf_col>0) --pdf_col; break;
  default:
   if (c<32 || c>126) break;
   if (pdf_col>=PDF_COLS) { pdf_col=0; if (++pdf_row>=PDF_ROWS) pdf_newpage (); }
   pdf_cur[pdf_row][pdf_col++]=(char)c; pdf_curused=1;
 }
}

/****************************************************************************/
/** WAV recording                                                          **/
/****************************************************************************/
static FILE *wav; static unsigned wav_bytes; static int wav_rate;
static void wav_header (void)
{
 unsigned char h[44]; unsigned d=wav_bytes,r=(unsigned)wav_rate,br=r*2;
 memcpy (h,"RIFF",4); { unsigned v=36+d; memcpy (h+4,&v,4); }
 memcpy (h+8,"WAVEfmt ",8); { unsigned v=16; memcpy (h+16,&v,4); }
 h[20]=1;h[21]=0;h[22]=1;h[23]=0; memcpy (h+24,&r,4); memcpy (h+28,&br,4);
 h[32]=2;h[33]=0;h[34]=16;h[35]=0; memcpy (h+36,"data",4); memcpy (h+40,&d,4);
 fseek (wav,0,SEEK_SET); fwrite (h,1,44,wav);
}
int Wav_Start (const char *path,int rate)
{
 Wav_Stop ();
 wav=fopen (path,"wb"); if (!wav) return 0;
 wav_bytes=0; wav_rate=rate>0? rate:44100; wav_header ();
 return 1;
}
void Wav_Stop (void)
{
 if (!wav) return;
 wav_header (); fclose (wav); wav=NULL;
}
int Wav_Active (void) { return wav!=NULL; }
void Wav_Feed (const void *s,int bytes)
{
 if (!wav || bytes<=0) return;
 fseek (wav,0,SEEK_END); fwrite (s,1,(size_t)bytes,wav); wav_bytes+=(unsigned)bytes;
}

/****************************************************************************/
/** Dumps                                                                  **/
/****************************************************************************/
int Dump_Memory (const char *path)
{
 FILE *f=fopen (path,"wb"); int a;
 if (!f) return 0;
 PeekMode=1;
 for (a=0;a<65536;++a) fputc ((int)(Z80_RDMEM ((dword)a)&255),f);
 PeekMode=0;
 fclose (f); return 1;
}
int Dump_VRAM (const char *path)
{
 FILE *f=fopen (path,"wb");
 if (!f) return 0;
 if (VDP.VRAM) fwrite (VDP.VRAM,1,(size_t)VDP.VRAMSize+1,f);
 fclose (f); return 1;
}

/****************************************************************************/
/** Typing a text file                                                     **/
/****************************************************************************/
static unsigned char *typebuf; static int typelen,typepos,typespeed,typewait;
int TypeFile_Start (const char *path,int cpf)
{
 FILE *f=fopen (path,"rb"); long n;
 free (typebuf); typebuf=NULL; typelen=typepos=0;
 if (!f) return 0;
 fseek (f,0,SEEK_END); n=ftell (f); fseek (f,0,SEEK_SET);
 if (n<=0 || n>(1<<20)) { fclose (f); return 0; }
 typebuf=(unsigned char *)malloc ((size_t)n);
 if (!typebuf) { fclose (f); return 0; }
 typelen=(int)fread (typebuf,1,(size_t)n,f); fclose (f);
 typespeed=cpf; typewait=0;
 return 1;
}
int TypeFile_Active (void) { return typebuf && typepos<typelen; }
static void type_poll (void)
{
 int n;
 if (!TypeFile_Active ()) return;
 if (typespeed<0) { if (++typewait<-typespeed) return; typewait=0; n=1; } else n=typespeed? typespeed:1;
 while (n-- && typepos<typelen)
 {
  unsigned char c=typebuf[typepos++];
  if (c=='\r') { if (typepos<typelen && typebuf[typepos]=='\n') ++typepos; c=13; }
  else if (c=='\n') c=13;
  else if (c=='\t') c=9;
  else if (c<32 || c>126) continue;
  AddToKeyboardBuffer (c);
 }
 if (typepos>=typelen) { free (typebuf); typebuf=NULL; }
}

/****************************************************************************/
/** Blank media                                                            **/
/****************************************************************************/
static int blank (const char *path,long size)
{
 FILE *f=fopen (path,"wb"); static unsigned char z[4096]; long i;
 if (!f) return 0;
 for (i=0;i<size;i+=sizeof(z)) fwrite (z,1,sizeof(z),f);
 fclose (f); return 1;
}
int Blank_Disk (const char *path) { return blank (path,160L*1024); }
int Blank_Tape (const char *path) { return blank (path,256L*1024); }

/****************************************************************************/
/** Per-frame work and shutdown                                            **/
/****************************************************************************/
void Extras_Poll (void)
{
 type_poll ();
 Modem_Frame ();
 if (pdf_on && pdf_dirty && ++pdf_quiet>=120) { pdf_quiet=0; pdf_write (); }
}
void Extras_Close (void)
{
 Modem_Close ();
 Pdf_Stop ();
 Wav_Stop ();
 free (typebuf); typebuf=NULL;
}
