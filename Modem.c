/** ADAMEm / ColEm-SDL ******************************************************/
/**                                Modem.c                                 **/
/**                                                                        **/
/** Modem.c: a Hayes-style modem that dials Telnet hosts. Transport-neutral **/
/** engine used behind the ADAM 8251 ports (Extras.c) and behind the CVOS  **/
/** 16550 UART (LinkPort.c, "-link modem"). Bytes in: Modem_Tx(); bytes    **/
/** out: Modem_RxReady()/Modem_Rx().                                       **/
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
#include "Modem.h"

/****************************************************************************/
/** Modem engine: Hayes AT commands, Telnet transport                     **/
/****************************************************************************/
int ModemEnabled=0;

#define RXQ 8192
static unsigned char rxq[RXQ];
static int rxh,rxt;
static void rxput (int c) { int n=(rxt+1)%RXQ; if (n!=rxh) { rxq[rxt]=(unsigned char)c; rxt=n; } }
static void rxstr (const char *s) { while (*s) rxput ((unsigned char)*s++); }

static sock_t sk=INVALID_SOCKET;
enum { M_CMD,M_DIALING,M_ONLINE };
static int mstate=M_CMD;
static int echo=1,verbose=1;
static char line[256]; static int linelen;
static int tn_state,tn_cmd;               /* Telnet filter                               */
static int plus_count; static unsigned idle_frames; static unsigned frame_no;
static unsigned last_tx_frame;
static char status_text[96]="Modem off";
static int wsa_up;

static void result (int code)
{
 static const char *w[]={"OK","CONNECT 1200","RING","NO CARRIER","ERROR","CONNECT 1200","NO DIALTONE","BUSY","NO ANSWER"};
 char b[40];
 if (verbose) { rxstr ("\r\n"); rxstr (w[code]); rxstr ("\r\n"); }
 else { sprintf (b,"%d\r",code==5?1:code>5?code:code); rxstr (b); }
}

static int net_init (void)
{
#ifdef _WIN32
 WSADATA d;
 if (!wsa_up && WSAStartup (MAKEWORD(2,2),&d)==0) wsa_up=1;
 return wsa_up;
#else
 return 1;
#endif
}

static void set_nonblock (sock_t s)
{
#ifdef _WIN32
 u_long on=1; ioctlsocket (s,FIONBIO,&on);
#else
 fcntl (s,F_SETFL,fcntl (s,F_GETFL,0)|O_NONBLOCK);
#endif
}

static void hangup (int report)
{
 if (sk!=INVALID_SOCKET) { closesocket (sk); sk=INVALID_SOCKET; }
 if (mstate!=M_CMD && report) result (3);
 mstate=M_CMD;
 tn_state=0;
 strcpy (status_text,ModemEnabled? "Modem: idle":"Modem off");
}

/* Look a dial string up: digits only go through modem.txt (number=host:port) */
static int resolve_dial (const char *dial,char *host,int hl,char *port,int pl)
{
 char buf[200]; const char *p=dial; char *c; int alld=1,i;
 while (*p=='T'||*p=='t'||*p=='P'||*p=='p'||*p==' ') ++p;
 strncpy (buf,p,sizeof(buf)-1); buf[sizeof(buf)-1]=0;
 for (i=0;buf[i];++i) if (!isdigit ((unsigned char)buf[i]) && buf[i]!='-' && buf[i]!=',') alld=0;
 if (alld && buf[0])
 {
  FILE *f=fopen ("modem.txt","r"); char l2[300],num[100]; int found=0,j,k;
  for (j=k=0;buf[j];++j) if (isdigit ((unsigned char)buf[j])) num[k++]=buf[j]; num[k]=0;
  if (f)
  {
   while (!found && fgets (l2,sizeof(l2),f))
   {
    char *eq=strchr (l2,'='); char key[100]; int a,b2;
    if (!eq) continue;
    *eq=0; for (a=b2=0;l2[a];++a) if (isdigit ((unsigned char)l2[a])) key[b2++]=l2[a]; key[b2]=0;
    if (!strcmp (key,num))
    { char *v=eq+1; while (*v==' ') ++v; v[strcspn (v,"\r\n ")]=0; strncpy (buf,v,sizeof(buf)-1); found=1; }
   }
   fclose (f);
  }
  if (!found) return 0;
 }
 c=strrchr (buf,':');
 if (c) { *c=0; strncpy (port,c+1,pl-1); port[pl-1]=0; } else strcpy (port,"23");
 strncpy (host,buf,hl-1); host[hl-1]=0;
 return host[0]!=0;
}

static void dial (const char *dial_s)
{
 char host[200],port[16]; struct addrinfo hints,*res=NULL;
 if (!net_init () || !resolve_dial (dial_s,host,sizeof(host),port,sizeof(port))) { result (4); return; }
 memset (&hints,0,sizeof(hints)); hints.ai_family=AF_UNSPEC; hints.ai_socktype=SOCK_STREAM;
 if (getaddrinfo (host,port,&hints,&res)!=0 || !res) { result (6); return; }
 sk=socket (res->ai_family,res->ai_socktype,res->ai_protocol);
 if (sk==INVALID_SOCKET) { freeaddrinfo (res); result (4); return; }
 set_nonblock (sk);
 if (connect (sk,res->ai_addr,(int)res->ai_addrlen)!=0 && !SOCK_ERR_WOULDBLOCK)
 { freeaddrinfo (res); closesocket (sk); sk=INVALID_SOCKET; result (7); return; }
 freeaddrinfo (res);
 mstate=M_DIALING;
 sprintf (status_text,"Modem: dialing %.60s:%s",host,port);
}

static void at_command (void)
{
 char *p=line; int i;
 line[linelen]=0;
 for (i=0;line[i];++i) line[i]=(char)toupper ((unsigned char)line[i]);
 while (*p==' ') ++p;
 if (p[0]!='A' || p[1]!='T') { if (p[0]) result (4); return; }
 p+=2;
 if (!*p) { result (0); return; }
 while (*p)
 {
  char c=*p++;
  switch (c)
  {
   case ' ': break;
   case 'Z': echo=1; verbose=1; hangup (0); break;
   case 'E': echo=(*p=='1')? 1:0; if (isdigit ((unsigned char)*p)) ++p; break;
   case 'V': verbose=(*p=='1')? 1:0; if (isdigit ((unsigned char)*p)) ++p; break;
   case 'H': if (isdigit ((unsigned char)*p)) ++p; hangup (0); break;
   case 'O': if (sk!=INVALID_SOCKET && mstate==M_CMD) { mstate=M_ONLINE; return; } result (4); return;
   case 'D': dial (p); return;
   case 'A': result (8); return;
   case 'M': case 'L': case 'X': case 'Q': case 'B': case 'C': case 'F': case 'N': case 'Y':
    if (isdigit ((unsigned char)*p)) ++p; break;
   case '&': if (*p) ++p; if (isdigit ((unsigned char)*p)) ++p; break;
   case 'S': while (isdigit ((unsigned char)*p)) ++p; if (*p=='='||*p=='?') { ++p; while (isdigit ((unsigned char)*p)) ++p; } break;
   case '+': case '%': while (*p) ++p; break;
   default: result (4); return;
  }
 }
 result (0);
}

void Modem_Tx (int v)
{
 if (!ModemEnabled) return;
 if (mstate==M_ONLINE && sk!=INVALID_SOCKET)
 {
  unsigned char b[2]; int n=0;
  b[n++]=(unsigned char)v; if (v==255) b[n++]=255;
  send (sk,(const char *)b,n,0);
  /* "+++" after silence returns to command mode */
  if (v=='+' && frame_no-last_tx_frame>=60) plus_count=1;
  else if (v=='+' && plus_count>0) { if (++plus_count==3) { mstate=M_CMD; plus_count=0; result (0); } }
  else plus_count=0;
  last_tx_frame=frame_no;
  return;
 }
 /* command mode */
 if (v=='\r') { if (echo) rxstr ("\r\n"); at_command (); linelen=0; }
 else if (v==8 || v==127) { if (linelen) { --linelen; if (echo) rxstr ("\b \b"); } }
 else if (v>=32 && linelen<(int)sizeof(line)-2) { line[linelen++]=(char)v; if (echo) rxput (v); }
}

static void telnet_in (unsigned char c)
{
 switch (tn_state)
 {
  case 0: if (c==255) tn_state=1; else rxput (c); break;
  case 1:
   if (c==255) { rxput (255); tn_state=0; }
   else if (c>=251 && c<=254) { tn_cmd=c; tn_state=2; }
   else if (c==250) tn_state=3;
   else tn_state=0;
   break;
  case 2:
  {
   unsigned char r[3]; r[0]=255;
   if (tn_cmd==253) { r[1]=252; }                                  /* DO x   -> WONT x  */
   else if (tn_cmd==251) { r[1]=(c==1||c==3)? 253:254; }          /* WILL x -> DO echo/SGA, else DONT */
   else { tn_state=0; break; }
   r[2]=c; if (sk!=INVALID_SOCKET) send (sk,(const char *)r,3,0);
   tn_state=0; break;
  }
  case 3: if (c==255) tn_state=4; break;                           /* skip subnegotiation */
  case 4: tn_state=(c==240)? 0:3; break;
 }
}

void Modem_Poll (void)
{
 unsigned char buf[512]; int n;
 if (!ModemEnabled || sk==INVALID_SOCKET) return;
 if (mstate==M_DIALING)
 {
  fd_set w,e; struct timeval tv={0,0};
  FD_ZERO (&w); FD_ZERO (&e); FD_SET (sk,&w); FD_SET (sk,&e);
  if (select ((int)sk+1,NULL,&w,&e,&tv)>0)
  {
   if (FD_ISSET (sk,&e)) { closesocket (sk); sk=INVALID_SOCKET; mstate=M_CMD; result (7); strcpy (status_text,"Modem: busy"); }
   else { mstate=M_ONLINE; strcpy (status_text,"Modem: online"); tn_state=0; plus_count=0; result (1); }
  }
  return;
 }
 n=recv (sk,(char *)buf,sizeof(buf),0);
 if (n>0) { int i; if (mstate==M_ONLINE) for (i=0;i<n;++i) telnet_in (buf[i]); }
 else if (n==0) hangup (1);
 else if (!SOCK_ERR_WOULDBLOCK) hangup (1);
}

int Modem_Set (int on)
{
 if (on && !net_init ()) return 0;
 ModemEnabled=on;
 if (!on) hangup (0);
 strcpy (status_text,on? "Modem: idle":"Modem off");
 return 1;
}
const char *Modem_Status (void) { return status_text; }


int Modem_Online (void) { return ModemEnabled && mstate==M_ONLINE; }
int Modem_RxReady (void) { return rxh!=rxt; }
int Modem_Rx (void)
{
 int c=0;
 if (rxh!=rxt) { c=rxq[rxh]; rxh=(rxh+1)%RXQ; }
 return c;
}
void Modem_Frame (void) { ++frame_no; Modem_Poll (); }
void Modem_Close (void) { hangup (0); }
