/****************************************************************************/
/**                               LinkPort.h                               **/
/**                                                                        **/
/** Serial link hardware for CVOS, bridged to TCP (see LINKPORT.md).       **/
/****************************************************************************/
#ifndef LINKPORT_H
#define LINKPORT_H

#define LINKPORT_UART_BASE 0x10         /* 16550 at 10H-17H                 */
#define LINKPORT_LATCH     0x18         /* bit-bang latch: bit0 TX, bit1 RX */

extern int LinkPort_On;                 /* nonzero: -link was given         */

/* "off", "loop", "listen:port" or "host:port". Returns 0 on a bad spec.    */
int  LinkPort_Set (const char *spec);
/* A port write. Returns 1 if the port belongs to the link alone; C0H/80H   */
/* (pin 8 of the controller cable) return 0 so the joysticks still see them.*/
int  LinkPort_Out (unsigned port,unsigned char val);
/* A read of the UART or the latch. Returns 0 if the port is not ours.      */
int  LinkPort_In (unsigned port,unsigned char *val);
/* Level of the cable on player 2 pin 6. nmi_off: the program has the video */
/* interrupt off, i.e. it is receiving and not just scanning controllers.   */
int  LinkPort_Pin6 (int nmi_off);
void LinkPort_Poll (void);              /* once per emulated interrupt      */
void LinkPort_Shutdown (void);
/* For the settings window: one line on the state of the link, and this  */
/* PC's IPv4 addresses separated by commas.                             */
void LinkPort_Status (char *out,int size);
void LinkPort_LocalAddresses (char *out,int size);

#endif
