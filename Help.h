/** ADAMEm: Coleco ADAM emulator ********************************************/
/**                                                                        **/
/**                                 Help.c                                 **/
/**                                                                        **/
/** This file contains the messages printed when the -help command line    **/
/** option is used                                                         **/
/**                                                                        **/
/** Copyright (C) Marcel de Kogel 1996,1997,1998,1999                      **/
/**     You are not allowed to distribute this software commercially       **/
/**     Please, notify me, if you make any changes to this file            **/
/****************************************************************************/

char *HelpText[] =
{
  "  -help [-he]                - Print this help page",
  "  -verbose [-vb] <flags>     - Select debugging messages [1]",
  "                                 0 - Silent      1 - Startup messages",
  "                                 2 - VDP         4 - Memory mapper",
  "                                 8 - Disk/Tape  16 - PCB operations",
  "A  -adam / -cv                - Select emulation model [-adam]",
  "C  -adam / -cv                - Select emulation model [-cv]",
  "                               adam - Coleco ADAM",
  "                               cv   - ColecoVision",
  "  -sgm <mode>                - Super Game Module [0]",
  "                                0 - no SGM   1 - SGM (ADAM: sound chip)",
  "                               -1 - SGM in ColecoVision mode only",
  "  -fujicart [-fc] <host:port> - FujiNet ColecoVision cartridge: fujinet-pc",
  "                               Bus-over-IP endpoint, or off [127.0.0.1:9995]",
  "  -vdp <chip>                - Select the video chip [tms9918]",
  "                               tms9918 - TMS9918A, drawn line by line",
  "                               f18a    - F18A (no NTSC filter)",
  "                               classic - TMS9918A, whole-frame drawing",
  "  -vtiming [-vtm] <profile>  - Scanline and frame length [auto]",
  "                               stock  - TMS9918A/9928A: 228 T-states a",
  "                                        line, 262 (313) lines a frame",
  "                               f18a   - F18A V1.9: 227.37 T-states a",
  "                                        line, 262.5 lines a frame",
  "                               f18a18 - F18A V1.8 or older: 229.09",
  "                                        T-states a line, 262.5 lines",
  "                               pico9918 - PICO9918 (VGA 640x480): 227.50",
  "                                        T-states a line, 262.5 lines.",
  "                                        Line and frame length only: that",
  "                                        chip draws each scanline in",
  "                                        software, so a register changed",
  "                                        inside a line does not show at",
  "                                        the beam position on it",
  "                               legacy - frame of 1/60 (1/50) s, as before",
  "                               auto   - stock, or f18a with -vdp f18a",
  "  -linecycles [-lc] <n>      - Own line length in T-states, e.g. 227.5",
  "                               [0 - the profile's]",
  "  -hoffset [-ho] <pixels>    - Move the point where a write to VDP",
  "                               register 7 shows on its scanline [0]",
  "  -modem [-mo] <0|1>         - Telnet modem on ports 5EH/5FH: AT, ATDT host[:port] [0]",
  "  -pdf [-pd] <file>          - Also write printer output to a PDF file",
  "  -g2mask [-g2m] <0|1>       - Graphics II pattern table mask [1]",
  "                               1 - as on the real TMS9918A/9928A and",
  "                                   the F18A: the low five bits of VDP",
  "                                   register 3 also mask the character",
  "                                   number used in the pattern table. A",
  "                                   program that sets Graphics II and",
  "                                   leaves register 3 at 80H shows only",
  "                                   the patterns of characters 0-7 (a",
  "                                   blank or wrong screen on a console);",
  "                                   register 3 = FFH or 9FH is not affected",
  "                               0 - as before: register 3 masks the",
  "                                   colour table only",
  "                               Not used by -vdp classic",
  "  -vramtiming [-vt] <0|1>    - TMS9918A VRAM access slots [0]",
  "  -link [-ln] <spec>         - CVOS link hardware over TCP [off]:",
  "                               listen:<port>, <host>:<port>, loop, off",
  "                               1 - VRAM accesses too fast for the",
  "                               TMS9918A are lost, as on real hardware",
  "  -speech [-spk] <module>    - Speech synthesizer module [0]",
  "                                 0 - none   1 - Lundy (43H-45H)",
  "                                 2 - EVE SS-CC (8255 at 48H-4BH)",
  "  -speechrom [-spr] <file>   - SP0256-AL2 mask ROM [sp0256-al2.bin]",
  "  -os7 <file>                - Select ColecoVision ROM image [OS7.rom]",
  "  -eos <file>                - Select EOS ROM image [EOS.rom]",
  "  -wp <file>                 - Select SmartWriter ROM image [WP.rom]",
  "  -exprom <file>             - Select Expansion ROM image [EXP.rom]",
  "  -ram <value>               - Select number of 64K expansion RAM pages [1]",
  "  -diska, -diskb, -diskc,    - Select disk/tape images to use [none]",
  "  -diskd, -tapea, -tapeb,",
  "  -tapec, -taped [-da...-td] <filename>",
  "  -diskspeed [-ds] <value>   - Set time it takes to read one block [100ms]",
  "  -tapespeed [-ts] <value>   - Set time it takes to read one block [100ms]",
#ifdef IDEHD
  "  -idehda [-idea] <file>,    - Select IDE hard drive image(s) to use",      
  "  -idehdb [-ideb] <file>       [hd_ide1.img, hd_ide2.img]",
#endif
  "  -snap [-sn] <filename>     - Load snapshot [none]",
  "  -autosnap [-asn] <mode>    - Select snapshot mode [0]",
  "                               0 - Do not automatically load/save snapshots",
  "                               1 - Automatically load/save snapshots",
  "  -cheat <code>              - Activate cheat [none]",
#ifdef MSDOS
  "  -printer [-pr] <filename>  - Select printer log file [PRN]",
  "  -lpt <filename>            - Select parallel port log file [PRN]",
#else
  "  -printer [-pr] <filename>  - Select printer log file [stdout]",
  "  -lpt <filename>            - Select parallel port log file [stdout]",
#endif
  "  -printertype [-pt] <value> - Select printer type [1]",
  "                               0 - ADAM Printer compatible",
  "                               1 - Generic/Text only",
  "                               2 - IBM Graphics compatible",
  "                               3 - Qume SPRINT 11 compatible",
  "  -cpuspeed [-cs] <speed>    - Set Z80 CPU speed [100%]",
  "  -ifreq [-if] <frequency>   - Set interrupt frequency [50Hz]",
  "  -sync [-sy] <mode>         - Select sync mode [1]",
  "                               0 - Do not sync emulation",
  "                               1 - Sync emulation on every VDP interrupt",
  "  -expansion [-ex] <mode>    - Select expansion module emulation [0]",
  "                               0 - None",
  "                               1 - Roller controller with mouse",
  "                               2 - Roller controller with analogue joystick",
  "                               3 - Driving module with analogue joystick",
  "                               4 - Driving module with mouse",
  "                               5 - Speed roller on both ports with mouse",
  "                               6 - Speed roller on port 1 with mouse",
  "                               7 - Speed roller on port 2 with mouse",
  "  -joystick [-js] <mode>     - Select joystick mode [1]",
  "                               0 - No joystick support  1 - Joystick support",
  "                               2 - Joystick at port 2   3 - Joystick at port 1",
  "  -sensitivity [-se] <value> - Select mouse/joystick sensitivity [200]",
  "                               1 - Maximum   1000 - Minimum",
  "  -swapbuttons [-sb] <flags> - Swap/Do not swap buttons [0]",
  "                               1 - Swap joystick buttons",
  "                               2 - Swap keyboard buttons",
  "                               4 - Swap mouse buttons",
  "  -keypad [-kp] <mode>       - Select numeric keypad operation [0]",
  "                               0 - Normal   1 - Reversed",
  "  -calibrate [-ca] <mode>    - Force/Do not force joystick calibration [0]",
  "                               0 - Do not force joystick calibration",
  "                               1 - Force joystick calibration",
  "  -keys [-ke] <string>       - Alter key mappings",
  "  -uperiod [-up] <value>     - Set max. nr. of interrupts per screen update [3]",
  "  -sprite <mode>             - Select sprite emulation method [0]",
  "                               0 - Show all sprites",
  "                               1 - Don't show more than 4 sprites per row",
  "  -palette [-pal] <value>    - Select palette [0]",
  "                               0 - Original   1 - V9938   2 - Original B&W",
  "                               3 - V9938 B&W",
  "  -video [-vi] <mode>        - Select video mode [0]",
#if defined(MSDOS)
  "                               0 - 320x200    1 - 256x192",
  "                               2 - 256x240",
#elif defined(LINUX_SVGA)
  "                               0 - 320x200    1 - 320x240",
#else
  "                               0 - 256x212    1 - 512x212    2 - 512x424",
#if defined(SDL)
  "                               3 - 1280x720   4 - 1920x1080",
  "  -composite [-comp] <value> - Video filter mode [0]",
  "                               0 - no filter  1 - ntsc composite",
  "  -persistence [-pers] <n>   - CRT persistence: mix n % of the previous",
  "                               picture into each one shown, 0 to 95 [0]",
  "                               0 - off, the picture is shown as it is",
  "                               Pictures that alternate every frame (two",
  "                               images shown in turn for more colours,",
  "                               sprite flicker, raster colours moving a",
  "                               line a frame) then mix as on a CRT TV.",
  "                               Moving objects leave a trail. The mix is",
  "                               made in linear light, on the window only:",
  "                               emulation, snapshots and F8 screen shots",
  "                               are not affected",
  "  -persistmode [-pm] <mode>  - What is mixed in [avg]",
  "                               avg   - the previous frame itself: with",
  "                                       -persistence 50, the exact 50/50",
  "                                       mix of two alternating pictures,",
  "                                       steady; a trail lasts one frame",
  "                               decay - the previous picture as shown:",
  "                                       fades like phosphor, longer",
  "                                       trails; alternating pictures keep",
  "                                       some flicker (50: 2/3 to 1/3)",
#endif
#endif
#if defined(MSDOS) || defined(LINUX_SVGA)
  "  -overscan [-os] <mode>     - Emulate/Do not emulate overscan colour [1]",
  "                               0 - Do not emulate overscan colour",
  "                               1 - Emulate overscan colour",
#endif
#ifdef TEXT80
  "  -tdos <mode>               - Select TDOS video [0]",
  "                               0 - 40 column  1 - 80 column",
#endif
#ifdef LINUX_SVGA
  "  -chipset <value>           - Select video chipset [1]",
  "                               0 - VGA        1 - Autodetect",
#endif
  "  -soundtrack [-st] <file>   - Select file for sound logging [NULL]",
#ifdef SOUND
  "  -sound [-so] <mode>        - Select sound mode [255]",
#ifdef MSDOS
  "                               0 - No sound      1 - PC Speaker",
  "                               2 - Adlib         3 - Adlib+SoundBlaster",
  "                               4 - SoundBlaster  5 - GUS",
  "                               6 - SB AWE32",
#endif
#ifdef UNIX
  "                               0 - No sound   1 - /dev/dsp",
#endif
  "                               255 - Detect",
#ifdef MSDOS
  "  -reverb [-re] <level>      - Select reverb send level [7]",
  "                               (SoundBlaster/SB AWE32 only)",
  "                               0 - Minimum  100 - Maximum",
  "  -chorus [-ch] <level>      - Select chorus send level [0]",
  "                               (SB AWE32 only)",
  "                               0 - Minimum  100 - Maximum",
  "  -stereo <level>            - Select stereo panning level [0]",
  "                               (SoundBlaster/SB AWE32 only)",
  "                               0 - Mono     100 - Maximum",
#endif
#ifdef MSDOS
  "  -soundquality [-sq] <value>- Select sound quality [3]",
  "                               (SoundBlaster only)",
#else
  "  -soundquality [-sq] <value>- Select sound quality [3]",
#endif
  "                               1 - Lowest     5 - Highest",
#ifdef MSDOS
  "  -speakerchannels [-sc] <channel list>",
  "                             - Select PC Speaker channel list [4,3,2,1]",
  "                               (PC Speaker only)",
#endif
  "  -volume [-vo] <volume>     - Select initial volume [10]",
  "                               0 - Silent    15 - Maximum",
#endif /* SOUND */
#ifdef UNIX_X
 #ifdef MITSHM
  "  -shm <mode>                - Use/Don't use MITSHM extensions for X [1]",
  "                               0 - Don't use SHM   1 - Use SHM",
 #endif
  "  -savecpu <mode>            - Save/Don't save CPU when inactive [1]",
  "                               0 - Don't save CPU   1 - Save CPU",
#endif
#ifdef DEBUG
  "  -trap [-tr] <address>      - Trap execution when PC reaches address [-1]",
#endif
  NULL
};

