/****************************************************************************/
/**                                                                        **/
/**                               LinkPort.c                               **/
/**                                                                        **/
/** The three link backends of CVOS, carried over one TCP byte stream:     **/
/**   10H-17H    16550 UART                                                **/
/**   18H        bit-bang latch, write bit 0 = TX, read bit 1 = RX         **/
/**   C0H/80H    controller cable: pin 8 low/high, pin 6 is read at FFH    **/
/** The bit-banged lines are decoded and generated as 9600 baud 8N1 in     **/
/** emulated T-states, so a program with wrong delay loops fails here too. **/
/****************************************************************************/

#include "LinkPort.h"
#include "Z80.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "SDL.h"

#ifdef _WIN32
# include <winsock2.h>
# include <ws2tcpip.h>
# pragma comment(lib, "Ws2_32.lib")
typedef SOCKET lp_socket_t;
# define LP_INVALID INVALID_SOCKET
# define lp_close(s)  closesocket(s)
# define lp_errno()   WSAGetLastError()
# define LP_EWOULDBLOCK WSAEWOULDBLOCK
# define LP_EINPROGRESS WSAEWOULDBLOCK
#else
# include <unistd.h>
# include <fcntl.h>
# include <sys/types.h>
# include <sys/socket.h>
# include <sys/select.h>
# include <netinet/in.h>
# include <netinet/tcp.h>
# include <netdb.h>
typedef int lp_socket_t;
# define LP_INVALID (-1)
# define lp_close(s)  close(s)
# define lp_errno()   errno
# define LP_EWOULDBLOCK EWOULDBLOCK
# define LP_EINPROGRESS EINPROGRESS
#endif
#ifndef MSG_NOSIGNAL
# define MSG_NOSIGNAL 0
#endif

extern int Verbose;

#define BIT_T       373                 /* 3579545 / 9600                   */
#define FIFO_SIZE   256
#define STALE_MS    500                 /* unread bytes are lost after this */
#define RECONNECT_MS 2000

int LinkPort_On=0;

static int  lp_loop=0,lp_listen=0,lp_port=0;
static char lp_host[128];

/* ---- TCP ---------------------------------------------------------------- */
static lp_socket_t lp_server=LP_INVALID,lp_sock=LP_INVALID;
static int      lp_connecting=0,lp_failed=0;

/* The waiting side takes up to three others (a four player game). What it */
/* sends goes to all of them; what they send reaches only this machine.    */
#define PEERS 3
static struct
{
 lp_socket_t s;
 unsigned char pkt[20];                 /* AA 55 len data[16] crc           */
 int n;
} peer[PEERS]={{LP_INVALID},{LP_INVALID},{LP_INVALID}};
static Uint32   lp_next_try=0;
static unsigned lp_pumped=0;

/* ---- received bytes ----------------------------------------------------- */
static struct { unsigned char b; Uint32 ms; } fifo[FIFO_SIZE];
static int fifo_head=0,fifo_tail=0;

static void fifo_put (unsigned char b)
{
 int next=(fifo_head+1)%FIFO_SIZE;
 if (next==fifo_tail) return;           /* full: overrun                    */
 fifo[fifo_head].b=b;
 fifo[fifo_head].ms=SDL_GetTicks ();
 fifo_head=next;
}

static int fifo_ready (void)
{
 while (fifo_tail!=fifo_head && SDL_GetTicks ()-fifo[fifo_tail].ms>STALE_MS)
  fifo_tail=(fifo_tail+1)%FIFO_SIZE;
 return fifo_tail!=fifo_head;
}

static unsigned char fifo_get (void)
{
 unsigned char b;
 if (!fifo_ready ()) return 0;
 b=fifo[fifo_tail].b;
 fifo_tail=(fifo_tail+1)%FIFO_SIZE;
 return b;
}

static void set_nonblock (lp_socket_t s)
{
#ifdef _WIN32
 u_long mode=1;
 ioctlsocket (s,FIONBIO,&mode);
#else
 fcntl (s,F_SETFL,fcntl(s,F_GETFL,0)|O_NONBLOCK);
#endif
}

static int socket_waiting (lp_socket_t s,int writing)
{
 fd_set f,e;
 struct timeval tv={0,0};
 FD_ZERO (&f); FD_ZERO (&e);
 FD_SET (s,&f); FD_SET (s,&e);
 return select ((int)(s+1),writing? NULL:&f,writing? &f:NULL,&e,&tv)>0;
}

static void drop_link (void)
{
 if (lp_sock!=LP_INVALID)
 {
  lp_close (lp_sock);
  lp_sock=LP_INVALID;
  if (Verbose) printf ("Link: connection closed\n");
 }
 lp_connecting=0;
 lp_next_try=SDL_GetTicks ()+RECONNECT_MS;
}

static int net_up (void)
{
#ifdef _WIN32
 static int up=0;
 WSADATA wsa;
 if (!up && WSAStartup (MAKEWORD(2,2),&wsa)==0) up=1;
 return up;
#else
 return 1;
#endif
}

static void start_socket (void)
{
 struct addrinfo hints,*res=NULL;
 char port[16];
 lp_socket_t s;
 int on=1,r;
 if (!net_up ()) return;
 memset (&hints,0,sizeof(hints));
 hints.ai_family=AF_INET;
 hints.ai_socktype=SOCK_STREAM;
 sprintf (port,"%d",lp_port);
 if (getaddrinfo (lp_listen? "0.0.0.0":lp_host,port,&hints,&res)!=0 || !res) return;
 s=socket (res->ai_family,res->ai_socktype,res->ai_protocol);
 if (s==LP_INVALID) { freeaddrinfo (res); return; }
 set_nonblock (s);
 if (lp_listen)
 {
  if (bind (s,res->ai_addr,(int)res->ai_addrlen)!=0 || listen (s,1)!=0)
  {
   printf ("Link: cannot listen on port %d\n",lp_port);
   lp_failed=1;
   lp_close (s);
  }
  else
  {
   lp_server=s;
   lp_failed=0;
   if (Verbose) printf ("Link: listening on port %d\n",lp_port);
  }
 }
 else
 {
  setsockopt (s,IPPROTO_TCP,TCP_NODELAY,(const char *)&on,sizeof(on));
  r=connect (s,res->ai_addr,(int)res->ai_addrlen);
  if (r==0 || lp_errno()==LP_EINPROGRESS || lp_errno()==LP_EWOULDBLOCK)
  {
   lp_sock=s;
   lp_connecting=(r!=0);
  }
  else lp_close (s);
 }
 freeaddrinfo (res);
}

static void peer_flush (int i)
{
 int k;
 for (k=0;k<peer[i].n;++k) fifo_put (peer[i].pkt[k]);
 peer[i].n=0;
}

/* Hold a packet until it is complete, so that two senders cannot mix */
/* their bytes. Anything that is not a packet passes straight on.     */
static void peer_byte (int i,unsigned char b)
{
 if (peer[i].n==0 && b!=0xAA) { fifo_put (b); return; }
 if (peer[i].n==1 && b!=0x55)
 {
  peer_flush (i);
  peer_byte (i,b);
  return;
 }
 peer[i].pkt[peer[i].n++]=b;
 if (peer[i].n>=3 && (peer[i].pkt[2]<1 || peer[i].pkt[2]>16 ||
                      peer[i].n==peer[i].pkt[2]+4))
  peer_flush (i);
}

static void peer_drop (int i)
{
 if (peer[i].s==LP_INVALID) return;
 lp_close (peer[i].s);
 peer[i].s=LP_INVALID;
 peer[i].n=0;
 if (Verbose) printf ("Link: a peer left\n");
}

static int peer_count (void)
{
 int i,n=0;
 for (i=0;i<PEERS;++i) n+=peer[i].s!=LP_INVALID;
 return n;
}

/* The waiting side: take newcomers and collect what each one sent. */
static void pump_peers (void)
{
 unsigned char buf[64];
 int i,k,n,on=1;
 if (socket_waiting (lp_server,0))
 {
  lp_socket_t s=accept (lp_server,NULL,NULL);
  if (s!=LP_INVALID)
  {
   for (i=0;i<PEERS && peer[i].s!=LP_INVALID;++i) ;
   if (i==PEERS) lp_close (s);           /* full                           */
   else
   {
    set_nonblock (s);
    setsockopt (s,IPPROTO_TCP,TCP_NODELAY,(const char *)&on,sizeof(on));
    peer[i].s=s;
    peer[i].n=0;
    if (Verbose) printf ("Link: peer connected (%d of %d)\n",peer_count (),PEERS);
   }
  }
 }
 for (i=0;i<PEERS;++i)
 {
  if (peer[i].s==LP_INVALID) continue;
  n=(int)recv (peer[i].s,(char *)buf,sizeof(buf),0);
  if (n>0) for (k=0;k<n;++k) peer_byte (i,buf[k]);
  else if (n==0 || lp_errno()!=LP_EWOULDBLOCK) peer_drop (i);
 }
}

/* Accept, finish a connect, and move what has arrived into the FIFO. */
static void pump (void)
{
 unsigned char buf[64];
 int i,n,err=0;
 socklen_t len=sizeof(err);
 if (lp_loop) return;
 if (lp_server!=LP_INVALID) { pump_peers (); return; }
 if (lp_sock==LP_INVALID)
 {
  if ((Sint32)(SDL_GetTicks ()-lp_next_try)<0) return;
  lp_next_try=SDL_GetTicks ()+RECONNECT_MS;
  start_socket ();
  return;
 }
 if (lp_connecting)
 {
  if (!socket_waiting (lp_sock,1)) return;
  if (getsockopt (lp_sock,SOL_SOCKET,SO_ERROR,(char *)&err,&len)!=0 || err)
  {
   drop_link ();
   return;
  }
  lp_connecting=0;
  if (Verbose) printf ("Link: connected to %s:%d\n",lp_host,lp_port);
 }
 n=(int)recv (lp_sock,(char *)buf,sizeof(buf),0);
 if (n>0) for (i=0;i<n;++i) fifo_put (buf[i]);
 else if (n==0 || lp_errno()!=LP_EWOULDBLOCK) drop_link ();
}

/* The receive loops poll thousands of times a frame: look at the socket    */
/* only about once per 100 microseconds of emulated time.                   */
static void pump_sometimes (void)
{
 unsigned now=Z80_CyclesNow ();
 if (now-lp_pumped<BIT_T) return;
 lp_pumped=now;
 pump ();
}

/* A byte leaves the console. */
static void transmit (unsigned char b)
{
 if (Verbose&32) printf ("Link: TX %02X\n",b);
 if (lp_loop) { fifo_put (b); return; }
 if (lp_server!=LP_INVALID)
 {
  int i;
  for (i=0;i<PEERS;++i)
   if (peer[i].s!=LP_INVALID &&
       send (peer[i].s,(const char *)&b,1,MSG_NOSIGNAL)!=1) peer_drop (i);
  return;
 }
 if (lp_sock==LP_INVALID || lp_connecting) return;   /* nobody there        */
 if (send (lp_sock,(const char *)&b,1,MSG_NOSIGNAL)!=1) drop_link ();
}

/* ---- bit-banged lines --------------------------------------------------- */
typedef struct
{
 int level;                             /* what the console drives          */
 int tx_busy,tx_bit;                    /* frame being decoded              */
 unsigned tx_start;
 unsigned char tx_byte;
 int rx_busy;                           /* frame being played to the console*/
 unsigned rx_start;
 unsigned char rx_byte;
} Line;

static Line latch,cable;

/* Take the samples (middle of each bit) that are due before now. */
static void line_sample (Line *l,unsigned now)
{
 while (l->tx_busy && (int)(now-(l->tx_start+l->tx_bit*BIT_T+BIT_T/2))>0)
 {
  if (l->tx_bit==0)
  {
   if (l->level) l->tx_busy=0;          /* a glitch, not a start bit        */
  }
  else if (l->tx_bit<=8)
   l->tx_byte=(unsigned char)((l->tx_byte>>1)|(l->level<<7));
  else
  {
   l->tx_busy=0;
   if (l->level && !lp_loop) transmit (l->tx_byte); /* else framing error   */
  }
  ++l->tx_bit;
 }
}

static void line_drive (Line *l,int level)
{
 unsigned now=Z80_CyclesNow ();
 line_sample (l,now);
 if (!l->tx_busy && l->level && !level)
 {
  l->tx_busy=1;
  l->tx_bit=0;
  l->tx_start=now;
 }
 l->level=level;
}

/* The level arriving at the console. may_start: a waiting byte may begin. */
static int line_receive (Line *l,int may_start)
{
 unsigned now,bit;
 if (lp_loop) return l->level;          /* TX wired straight to RX          */
 pump_sometimes ();
 now=Z80_CyclesNow ();
 if (l->rx_busy)
 {
  bit=(now-l->rx_start)/BIT_T;
  if (bit==0) return 0;
  if (bit<=8) return (l->rx_byte>>(bit-1))&1;
  if (bit<12) return 1;                 /* stop bit and a little idle       */
  l->rx_busy=0;
 }
 if (may_start && fifo_ready ())
 {
  l->rx_byte=fifo_get ();
  l->rx_start=now;
  l->rx_busy=1;
  return 0;
 }
 return 1;
}

/* ---- 16550 -------------------------------------------------------------- */
static unsigned char ier,lcr,mcr,scr,dll,dlm;

static void uart_write (int reg,unsigned char v)
{
 switch (reg)
 {
  case 0: if (lcr&0x80) dll=v;
          else if (mcr&0x10) fifo_put (v);    /* internal loopback          */
          else transmit (v);
          break;
  case 1: if (lcr&0x80) dlm=v; else ier=v; break;
  case 2: if (v&0x02) fifo_tail=fifo_head; break;
  case 3: lcr=v; break;
  case 4: mcr=v; break;
  case 7: scr=v; break;
 }
}

static unsigned char uart_read (int reg)
{
 pump_sometimes ();
 switch (reg)
 {
  case 0: return (lcr&0x80)? dll:fifo_get ();
  case 1: return (lcr&0x80)? dlm:ier;
  case 2: return 0xC1;                  /* FIFOs on, no interrupt pending   */
  case 3: return lcr;
  case 4: return mcr;
  case 5: return (unsigned char)(0x60|(fifo_ready ()? 0x01:0x00));
  case 6: return 0xB0;                  /* DCD, DSR, CTS                    */
  default: return scr;
 }
}

/* ======================================================================= */
int LinkPort_Out (unsigned port,unsigned char val)
{
 if (port>=LINKPORT_UART_BASE && port<LINKPORT_UART_BASE+8)
 {
  uart_write (port-LINKPORT_UART_BASE,val);
  return 1;
 }
 if (port==LINKPORT_LATCH) { line_drive (&latch,val&1); return 1; }
 if ((port&0xE0)==0xC0) line_drive (&cable,0);
 else if ((port&0xE0)==0x80) line_drive (&cable,1);
 return 0;
}

int LinkPort_In (unsigned port,unsigned char *val)
{
 if (port>=LINKPORT_UART_BASE && port<LINKPORT_UART_BASE+8)
 {
  *val=uart_read (port-LINKPORT_UART_BASE);
  return 1;
 }
 if (port==LINKPORT_LATCH)
 {
  *val=(unsigned char)(line_receive (&latch,1)? 0xFF:0xFD);
  return 1;
 }
 return 0;
}

int LinkPort_Pin6 (int nmi_off)
{
 return line_receive (&cable,nmi_off);
}

void LinkPort_Poll (void)
{
 if (!LinkPort_On) return;
 /* the last byte of a packet has no edge after it: finish it here */
 line_sample (&latch,Z80_CyclesNow ());
 line_sample (&cable,Z80_CyclesNow ());
 pump ();
}

void LinkPort_Shutdown (void)
{
 int i;
 drop_link ();
 for (i=0;i<PEERS;++i) peer_drop (i);
 if (lp_server!=LP_INVALID) { lp_close (lp_server); lp_server=LP_INVALID; }
 LinkPort_On=0;
}

void LinkPort_Status (char *out,int size)
{
 if (!LinkPort_On) snprintf (out,size,"Off");
 else if (lp_loop) snprintf (out,size,"Loopback plug");
 else if (lp_listen && peer_count ()) snprintf (out,size,"Connected (%d of %d others)",peer_count (),PEERS);
 else if (lp_sock!=LP_INVALID && !lp_connecting) snprintf (out,size,"Connected");
 else if (lp_listen && lp_failed) snprintf (out,size,"Cannot use port %d (already taken?)",lp_port);
 else if (lp_listen) snprintf (out,size,"Waiting for the other PC on port %d",lp_port);
 else snprintf (out,size,"Not connected yet, trying %s:%d",lp_host,lp_port);
}

void LinkPort_LocalAddresses (char *out,int size)
{
 struct addrinfo hints,*res=NULL,*p;
 char name[256],one[64];
 out[0]='\0';
 if (!net_up () || gethostname (name,sizeof(name))!=0) return;
 memset (&hints,0,sizeof(hints));
 hints.ai_family=AF_INET;
 hints.ai_socktype=SOCK_STREAM;
 if (getaddrinfo (name,NULL,&hints,&res)!=0) return;
 for (p=res;p;p=p->ai_next)
  if (!getnameinfo (p->ai_addr,(socklen_t)p->ai_addrlen,one,sizeof(one),
                    NULL,0,NI_NUMERICHOST)
      && (int)(strlen (out)+strlen (one)+3)<size)
  {
   if (out[0]) strcat (out,", ");
   strcat (out,one);
  }
 freeaddrinfo (res);
}

int LinkPort_Set (const char *spec)
{
 const char *colon;
 size_t n;
 LinkPort_Shutdown ();
 lp_loop=lp_listen=lp_failed=0;
 lp_next_try=0;
 fifo_head=fifo_tail=0;
 memset (&latch,0,sizeof(latch)); latch.level=1;
 memset (&cable,0,sizeof(cable)); cable.level=1;
 ier=lcr=mcr=scr=dll=dlm=0;
 if (!strcmp (spec,"off")) return 1;
 if (!strcmp (spec,"loop")) { lp_loop=1; LinkPort_On=1; return 1; }
 colon=strrchr (spec,':');
 if (!colon) return 0;
 n=(size_t)(colon-spec);
 if (!n || n>=sizeof(lp_host)) return 0;
 memcpy (lp_host,spec,n);
 lp_host[n]='\0';
 lp_port=atoi (colon+1);
 if (lp_port<1 || lp_port>65535) return 0;
 lp_listen=!strcmp (lp_host,"listen");
 LinkPort_On=1;
 return 1;
}
