#ifndef MODEM_H
#define MODEM_H
#ifdef __cplusplus
extern "C" {
#endif
/* Hayes-style modem; ATDT host[:port] opens a Telnet connection. */
extern int ModemEnabled;
int  Modem_Set (int on);
const char *Modem_Status (void);
int  Modem_Online (void);          /* 1 while connected and in data mode */
void Modem_Tx (int v);             /* a byte from the computer           */
int  Modem_RxReady (void);         /* a byte for the computer is waiting */
int  Modem_Rx (void);
void Modem_Poll (void);            /* service the socket                 */
void Modem_Frame (void);           /* once per emulated frame            */
void Modem_Close (void);
#ifdef __cplusplus
}
#endif
#endif
