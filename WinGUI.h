/** ADAMEm: Coleco ADAM emulator ********************************************/
/**                                                                        **/
/**                                WinGUI.h                                **/
/**                                                                        **/
/** Windows menu bar for adamemw.exe (built with WIN_GUI). Every command   **/
/** line option has a menu entry; settings are kept in adamemw.cfg next to **/
/** the program, so the menus and the options file always agree.          **/
/****************************************************************************/
#ifndef WINGUI_H
#define WINGUI_H

#ifdef WIN_GUI
#include <SDL.h>

void WinGUI_OpenLog (void);                   /* stdout -> adamemw.log       */
void WinGUI_AddArgs (int argc,char *argv[]); /* options in effect, in order */
void WinGUI_Attach (SDL_Window *win);         /* add the menu bar            */
void WinGUI_Event (const SDL_Event *ev);      /* menu commands, dropped files*/
void WinGUI_Resize (SDL_Window *win,int w,int h); /* picture size      */
void WinGUI_FullscreenBegin (SDL_Window *win); /* hide the menu bar      */
void WinGUI_FullscreenEnd (SDL_Window *win);   /* and bring it back      */
int  WinGUI_Restarting (const char **snap);   /* new machine asked for?      */
int  ADAMEm_ChangeCart (const char *file);    /* ADAMEm.c: 0 = restart       */
#endif

#endif
