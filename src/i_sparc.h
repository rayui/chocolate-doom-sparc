//
// SPARC port (Solaris, cgfourteen / SX): everything i_video.c
// needs, behind a handful of calls.  On any other machine they do
// nothing.
//
//   i_sparc_opt.h     settings
//   i_sparc_sx.h      the SX accelerator
//   i_sparc_vsync.h   tear avoidance
//   i_sparc_draw.h    drawing the picture; effects, terminal mode
//   i_cg14.h         in a window under X: finding it in the framebuffer
//   i_suncons.h      on the bare console: video mode, keyboard, mouse
//
// This file is included by i_video.c only.
//

#ifndef I_SPARC_H
#define I_SPARC_H

#if defined(__sun) && defined(__sparc)

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <sys/ioccom.h>
#include <sys/fbio.h>
#include <sys/cg14io.h>
#include <sys/cg14reg.h>
#include <sys/cg6reg.h>
#include <sys/sxio.h>
#include <sys/sxreg.h>
#include <sys/kbio.h>
#include <sys/kbd.h>
#include <sys/vuid_event.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include "SDL_syswm.h"

#define I_SPARC_SUPPORTED

#include "i_sparc_opt.h"
#include "i_sparc_sx.h"
#include "i_sparc_vsync.h"
#include "i_sparc_draw.h"
#include "i_cg14.h"
#include "i_suncons.h"

// At startup, before SDL's video is set up.  Returns true if the game
// has taken over the console, in which case SDL should be given a
// video driver that does nothing.

static boolean I_SPARC_ConsoleInit(void)
{
    return I_SunCons_Wanted() && I_SunCons_Init();
}

static boolean I_SPARC_OnConsole(void)
{
    return sc.active;
}

// Read the console's keyboard and mouse.  Returns false if not on the
// console, when input comes through SDL as usual.

static boolean I_SPARC_ConsoleInput(boolean want_mouse, boolean no_vert)
{
    if (!sc.active)
    {
        return false;
    }

    I_SunCons_PollInput(want_mouse, no_vert);
    return true;
}

// The look-up tables of Chocolate Doom's scalers that stretch the
// picture (aspect_ratio_correct) take a quarter of a minute to make on
// this machine.  The console never uses them, and under X the modes
// that are a whole multiple of 320x240 are drawn by SPARC_DrawTall()
// even when the picture has to go through SDL.  Returns true if mode
// needs no tables.

static boolean I_SPARC_NoTables(screen_mode_t *mode)
{
    return sc.active || SPARC_TallMode(mode);
}

// Draw the picture in such a mode; false if mode isn't one.

static boolean I_SPARC_DrawTall(screen_mode_t *mode, const byte *src,
                               byte *dest, int pitch)
{
    return SPARC_DrawTall(mode, src, dest, pitch);
}

// The settings kept in the configuration file.

static void I_SPARC_BindVariables(void)
{
    SPARC_BindSettings();
}

// The game has a new palette: change it to suit the mode.

static void I_SPARC_Palette(SDL_Color *palette)
{
    if (SPARC_Terminal())
    {
        SPARC_TerminalPalette(palette);
    }
}

// Draw a frame on the console.  Returns false if not on the console.

static boolean I_SPARC_ConsoleFrame(byte *src, SDL_Color *palette,
                                   boolean *palette_to_set)
{
    if (!sc.active)
    {
        return false;
    }

    if (*palette_to_set)
    {
        I_SunCons_SetPalette(palette);
        *palette_to_set = false;
    }

    I_SunCons_Blit(src);
    return true;
}

// Draw a frame straight into the framebuffer under an X window.
// Returns false if the frame has to go through SDL instead.

static boolean I_SPARC_WindowFrame(byte *src, SDL_Surface *screen,
                                  screen_mode_t *mode)
{
    return I_CG14_Frame(src, screen, mode);
}

// SDL is about to destroy or recreate the window.

static void I_SPARC_WindowGone(void)
{
    I_CG14_Detach();
}

static void I_SPARC_Shutdown(void)
{
    I_CG14_Detach();
    I_SunCons_Shutdown();
}

#else

static inline boolean I_SPARC_ConsoleInit(void) { return false; }
static inline boolean I_SPARC_OnConsole(void) { return false; }
static inline boolean I_SPARC_ConsoleInput(boolean want_mouse,
                                          boolean no_vert) { return false; }
static inline boolean I_SPARC_NoTables(screen_mode_t *mode) { return false; }
static inline boolean I_SPARC_DrawTall(screen_mode_t *mode, const byte *src,
                                      byte *dest, int pitch)
{ return false; }
static inline void I_SPARC_BindVariables(void) { }
static inline void I_SPARC_Palette(SDL_Color *palette) { }
static inline boolean I_SPARC_ConsoleFrame(byte *src, SDL_Color *palette,
                                          boolean *palette_to_set)
{ return false; }
static inline boolean I_SPARC_WindowFrame(byte *src, SDL_Surface *screen,
                                         screen_mode_t *mode)
{ return false; }
static inline void I_SPARC_WindowGone(void) { }
static inline void I_SPARC_Shutdown(void) { }

#endif /* __sun && __sparc */

#endif /* #ifndef I_SPARC_H */
