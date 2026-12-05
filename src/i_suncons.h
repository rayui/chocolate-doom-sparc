//
// SPARCstation 20 port: run on the bare Solaris console, without X.
//
//  * Video: the cgfourteen is switched to a 1280x480 mode with
//    VGA-like sync rates (54MHz pixel clock, the slowest the driver
//    will accept), and Doom's 320x200 screen is drawn 4x wide and 2x
//    tall straight into the 8-bit framebuffer.  The palette goes
//    through the driver's colour lookup tables.
//  * Input: raw up/down events from /dev/kbd, and deltas from
//    /dev/mouse.
//  * Everything is put back on exit: resolution, colour tables,
//    screen contents, keyboard and mouse modes.
//
// Used when there is no DISPLAY (and SDL_VIDEODRIVER isn't set), or
// when -console is given.  SDL's dummy video driver is used underneath
// so the rest of i_video.c carries on as normal.
//
// Environment:
//   DOOM_INTERLACE   (or -interlace) alternate frames draw alternate
//                    screen lines.  Needs the SX accelerator.
//   DOOM_VSYNC       (or -vsync) avoid tearing by timing each screen
//                    update against the monitor's beam (see i_cg14.h).
//   DOOM_NOSX        don't use the SX accelerator.
//
// This file is included by i_video.c only.
//

#ifndef I_SUNCONS_H
#define I_SUNCONS_H

#if defined(__sun) && defined(__sparc)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <sys/ioccom.h>
#include <sys/cg14io.h>
#include <sys/kbio.h>
#include <sys/kbd.h>
#include <sys/vuid_event.h>

#define I_SUNCONS_SUPPORTED

#define SC_NORM_W 1280
#define SC_NORM_H 1024
#define SC_NORM_PIXFREQ 135000000

#define SC_GAME_W 1280
#define SC_GAME_H 480

// The console's normal mode, as the PROM sets it up (1280x1024x76).

static struct mdi_set_resolution sc_res_normal =
    { 135000000, 81130, 32, 64, 288, 1280, 384, 76, 2, 8, 32, 1024, 42 };

// 1280x480 at about 32.5kHz / 62Hz.

static struct mdi_set_resolution sc_res_game =
    { 54000000, 32452, 32, 192, 160, 1280, 384, 62, 10, 2, 33, 480, 45 };

static const int sc_luts[2] = { MDI_CLUT1, MDI_CLUT2 };

static struct
{
    boolean active;         // console mode in use
    boolean restored;       // everything already put back
    boolean signals_set;

    int fb_fd;
    byte *fb;               // mapping of the 1280x480 screen
    byte *saved_screen;     // copy of the 1280x1024 console screen

    boolean lut_saved[2];
    byte lut_a[2][256], lut_r[2][256], lut_g[2][256], lut_b[2][256];

    int kbd_fd;
    int kbd_old_trans, kbd_old_direct;
    boolean kbd_set;

    int ms_fd;
    int ms_old_format;
    boolean ms_set;

    boolean shift_down;
    int buttons;

    boolean full_redraw;
    byte prev[SCREENWIDTH * SCREENHEIGHT];
    uint32_t expand[256];

    // SX accelerator (see i_cg14.h); sx_regs is NULL if not in use.

    int sx_fd;
    volatile struct sx_register_address *sx_regs;
    byte *sx_fb;            // SX view of fb
    byte *sx_stage;         // uncached copy of the rows being drawn
    byte *sx_stageview;     // SX view of sx_stage
    size_t sx_stagelen;
    boolean interlace;
    hrtime_t copy_ns;
    hrtime_t row_time[SCREENHEIGHT];
    unsigned int field;
    byte pending[SCREENHEIGHT];     // other field of this row is stale

    // -noise / -smooth (see i_cg14.h): the board is put in 32-bit
    // pixel mode, the picture goes in the blue plane as before, and
    // the display hardware blends in a second source for each pixel.

    boolean comb;           // -comb: interleave with a shifted copy
    boolean fx;             // 32-bit mode with blending in use
    boolean fx_grain, fx_smooth;
    int fx_strength;
    byte *xp, *gp;          // X and green planes
    byte *sx_gp;            // SX view of the green plane
    boolean xlut_saved;
    byte xlut_old[4];
    unsigned int fx_seed;
} sc;

#define SC_PIC_Y ((SC_GAME_H - SCREENHEIGHT * 2) / 2)
#define SC_PIC_H (SCREENHEIGHT * 2)

// New random numbers for one row of the picture: in the green plane
// for plain grain, in the X plane (a choice of three blend entries)
// for grain with smoothing.

static void SC_FxNoiseRow(int y)
{
    unsigned int *p = (unsigned int *)
        ((sc.fx_smooth ? sc.xp : sc.gp) + (SC_PIC_Y + y) * SC_GAME_W);
    int i;

    if (sc.fx_smooth)
    {
        static const unsigned int pick[4] = { 1, 2, 3, 1 };

        for (i = 0; i < SC_GAME_W / 4; ++i)
        {
            unsigned int v;

            sc.fx_seed = sc.fx_seed * 1103515245 + 12345;
            v = sc.fx_seed >> 12;
            p[i] = (pick[v & 3] << 24) | (pick[(v >> 2) & 3] << 16)
                 | (pick[(v >> 4) & 3] << 8) | pick[(v >> 6) & 3];
        }
    }
    else
    {
        for (i = 0; i < SC_GAME_W / 4; ++i)
        {
            sc.fx_seed = sc.fx_seed * 1103515245 + 12345;
            p[i] = sc.fx_seed ^ (sc.fx_seed >> 13);
        }
    }
}

// The header only says "int" for the pixel mode call's argument: try
// it as the value itself, then as a pointer to it.  Returns true once
// the driver reports the mode wanted.

static boolean SC_PixelMode(int mode)
{
    struct mdi_cfginfo cfg;
    int v = mode;
    int r1, e1, r2 = 0, e2 = 0;

    r1 = ioctl(sc.fb_fd, MDI_SET_PIXELMODE, mode);
    e1 = errno;

    if (ioctl(sc.fb_fd, MDI_GET_CFGINFO, &cfg) == 0
     && cfg.mdi_mode == mode)
    {
        return true;
    }

    r2 = ioctl(sc.fb_fd, MDI_SET_PIXELMODE, &v);
    e2 = errno;

    if (ioctl(sc.fb_fd, MDI_GET_CFGINFO, &cfg) == 0
     && cfg.mdi_mode == mode)
    {
        return true;
    }

    printf("I_SunCons: pixel mode %d: by value %d (%s), by pointer %d "
           "(%s), driver says mode %d.\n", mode, r1,
           r1 < 0 ? strerror(e1) : "ok", r2, r2 < 0 ? strerror(e2) : "ok",
           (int) cfg.mdi_mode);
    return false;
}

// Switch the board to 32-bit pixels and set up the blend.  Called with
// the 1280x480 resolution already set and nothing mapped.  Returns
// false, with the board back in 8-bit mode, if it can't be done.

static boolean SC_FxInit(void)
{
    static byte entries[4] = { 0x44, 0x66, 0x56, 0xa6 };
    struct mdi_set_xlut xl;
    size_t len = SC_GAME_W * SC_GAME_H;
    void *b, *x, *g, *r;
    int y;

    if (!SC_PixelMode(MDI_32_PIX))
    {
        printf("I_SunCons: can't set 32-bit pixels; no grain or "
               "smoothing.\n");
        SC_PixelMode(MDI_8_PIX);
        return false;
    }

    b = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, sc.fb_fd,
             MDI_PLANAR_B32_MAP);
    x = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, sc.fb_fd,
             MDI_PLANAR_X32_MAP);
    g = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, sc.fb_fd,
             MDI_PLANAR_G32_MAP);
    r = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, sc.fb_fd,
             MDI_PLANAR_R32_MAP);

    if (b == MAP_FAILED || x == MAP_FAILED || g == MAP_FAILED
     || r == MAP_FAILED)
    {
        if (b != MAP_FAILED) munmap(b, len);
        if (x != MAP_FAILED) munmap(x, len);
        if (g != MAP_FAILED) munmap(g, len);
        if (r != MAP_FAILED) munmap(r, len);
        printf("I_SunCons: can't map the 32-bit planes: %s\n",
               strerror(errno));
        SC_PixelMode(MDI_8_PIX);
        return false;
    }

    memset(b, 0, len);
    memset(x, 0, len);
    memset(g, 0, len);
    memset(r, 0, len);
    munmap(r, len);

    sc.fb = (byte *) b;
    sc.xp = (byte *) x;
    sc.gp = (byte *) g;

    // X look-up entries: 0 = the picture alone (the border); 1 = the
    // picture through table 1 blended with the green plane through
    // table 2; 2 and 3 = the same through tables 1/1 and 2/2.  The
    // mask is the bits to change, whatever the header says.

    memset(&xl, 0, sizeof(xl));
    xl.mask = 0xff;
    xl.index = 0;
    xl.count = 4;
    xl.xbuf = sc.xlut_old;
    sc.xlut_saved = ioctl(sc.fb_fd, MDI_GET_XLUT, &xl) == 0;
    xl.xbuf = entries;
    ioctl(sc.fb_fd, MDI_SET_XLUT, &xl);

    sc.fx_seed = 4711;

    for (y = 0; y < SC_PIC_H; ++y)
    {
        // Smoothing: each game row's lower screen row would only be
        // averaged with itself, so it is left unblended and the green
        // plane is never written there.

        if (sc.fx_smooth && (y & 1) != 0)
        {
            continue;
        }

        memset(sc.xp + (SC_PIC_Y + y) * SC_GAME_W, 1, SC_GAME_W);

        if (sc.fx_grain)
        {
            SC_FxNoiseRow(y);
        }
    }

    printf("I_SunCons: 32-bit pixels:%s%s.\n",
           sc.fx_smooth ? " smoothing" : "", sc.fx_grain ? " grain" : "");

    return true;
}

static void SC_FxShutdown(void)
{
    struct mdi_set_xlut xl;
    size_t len = SC_GAME_W * SC_GAME_H;

    if (!sc.fx)
    {
        return;
    }

    sc.fx = false;

    if (sc.xlut_saved)
    {
        memset(&xl, 0, sizeof(xl));
        xl.mask = 0xff;
        xl.index = 0;
        xl.count = 4;
        xl.xbuf = sc.xlut_old;
        ioctl(sc.fb_fd, MDI_SET_XLUT, &xl);
    }

    memset(sc.xp, 0, len);
    memset(sc.gp, 0, len);
    memset(sc.fb, 0, len);
    munmap((void *) sc.xp, len);
    munmap((void *) sc.gp, len);
    munmap((void *) sc.fb, len);
    sc.fb = NULL;

    SC_PixelMode(MDI_8_PIX);
}

static void SC_SXShutdown(void)
{
    if (sc.sx_regs == NULL)
    {
        return;
    }

    while (sc.sx_regs->s_csr & CG14_SX_BUSY)
    {
    }

    munmap((void *) sc.sx_fb, SC_GAME_W * SC_GAME_H);

    if (sc.sx_gp != NULL)
    {
        munmap((void *) sc.sx_gp, SC_GAME_W * SC_GAME_H);
        sc.sx_gp = NULL;
    }

    munmap((void *) sc.sx_stageview, sc.sx_stagelen);
    munmap((void *) sc.sx_regs, 4096);
    close(sc.sx_fd);
    sc.sx_regs = NULL;
}

static void SC_SXInit(void)
{
    sx_cachectrl_t cc;
    void *regs, *fb, *view;

    if (getenv("DOOM_NOSX") != NULL)
    {
        return;
    }

    sc.sx_fd = open("/dev/sx0", O_RDWR);

    if (sc.sx_fd < 0)
    {
        return;
    }

    sc.sx_stagelen = (SCREENWIDTH * SCREENHEIGHT + 8191) & ~8191;

    if (sc.sx_stage == NULL)
    {
        sc.sx_stage = memalign(4096, sc.sx_stagelen);
    }

    if (sc.sx_stage == NULL)
    {
        close(sc.sx_fd);
        return;
    }

    memset(sc.sx_stage, 0, sc.sx_stagelen);

    cc.sc_cmd = SX_PREP_FORSX;
    cc.sc_orig_vaddr = (uint_t) sc.sx_stage;
    cc.sc_len = sc.sx_stagelen;

    if (ioctl(sc.sx_fd, SX_CACHE_CTRL, &cc) < 0)
    {
        close(sc.sx_fd);
        return;
    }

    regs = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE, sc.sx_fd,
                SX_REG_MAP);
    fb = mmap(0, SC_GAME_W * SC_GAME_H, PROT_READ | PROT_WRITE,
              MAP_PRIVATE, sc.sx_fd, (off_t) sc.fb);
    view = mmap(0, sc.sx_stagelen, PROT_READ | PROT_WRITE, MAP_PRIVATE,
                sc.sx_fd, (off_t) sc.sx_stage);

    if (regs == MAP_FAILED || fb == MAP_FAILED || view == MAP_FAILED)
    {
        if (regs != MAP_FAILED) munmap(regs, 4096);
        if (fb != MAP_FAILED) munmap(fb, SC_GAME_W * SC_GAME_H);
        if (view != MAP_FAILED) munmap(view, sc.sx_stagelen);
        close(sc.sx_fd);
        return;
    }

    if (sc.fx && sc.fx_smooth)
    {
        void *gv = mmap(0, SC_GAME_W * SC_GAME_H, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE, sc.sx_fd, (off_t) sc.gp);

        sc.sx_gp = gv == MAP_FAILED ? NULL : (byte *) gv;
    }

    sc.sx_fb = (byte *) fb;
    sc.sx_stageview = (byte *) view;
    sc.sx_regs = (volatile struct sx_register_address *) regs;

    printf("I_SunCons: using the SX accelerator.\n");
}

// Sun type 4/5 keyboard: key station code -> Doom key.

static const struct
{
    unsigned char code;
    int key;
} sc_keymap[] =
{
    { 29, KEY_ESCAPE },
    { 5, KEY_F1 }, { 6, KEY_F2 }, { 8, KEY_F3 }, { 10, KEY_F4 },
    { 12, KEY_F5 }, { 14, KEY_F6 }, { 16, KEY_F7 }, { 17, KEY_F8 },
    { 18, KEY_F9 }, { 7, KEY_F10 }, { 9, KEY_F11 }, { 11, KEY_F12 },
    { 42, '`' },
    { 30, '1' }, { 31, '2' }, { 32, '3' }, { 33, '4' }, { 34, '5' },
    { 35, '6' }, { 36, '7' }, { 37, '8' }, { 38, '9' }, { 39, '0' },
    { 40, KEY_MINUS }, { 41, KEY_EQUALS }, { 43, KEY_BACKSPACE },
    { 53, KEY_TAB },
    { 54, 'q' }, { 55, 'w' }, { 56, 'e' }, { 57, 'r' }, { 58, 't' },
    { 59, 'y' }, { 60, 'u' }, { 61, 'i' }, { 62, 'o' }, { 63, 'p' },
    { 64, '[' }, { 65, ']' }, { 88, '\\' },
    { 119, KEY_CAPSLOCK },
    { 77, 'a' }, { 78, 's' }, { 79, 'd' }, { 80, 'f' }, { 81, 'g' },
    { 82, 'h' }, { 83, 'j' }, { 84, 'k' }, { 85, 'l' },
    { 86, ';' }, { 87, '\'' }, { 89, KEY_ENTER },
    { 99, KEY_RSHIFT }, { 110, KEY_RSHIFT },
    { 100, 'z' }, { 101, 'x' }, { 102, 'c' }, { 103, 'v' }, { 104, 'b' },
    { 105, 'n' }, { 106, 'm' }, { 107, ',' }, { 108, '.' }, { 109, '/' },
    { 76, KEY_RCTRL },
    { 19, KEY_RALT }, { 13, KEY_RALT },
    { 120, KEY_RALT }, { 122, KEY_RALT },       // the Meta (diamond) keys
    { 121, ' ' },
    { 20, KEY_UPARROW }, { 24, KEY_LEFTARROW },
    { 27, KEY_DOWNARROW }, { 28, KEY_RIGHTARROW },
    { 44, KEY_INS }, { 52, KEY_HOME }, { 96, KEY_PGUP },
    { 66, KEY_DEL }, { 74, KEY_END }, { 123, KEY_PGDN },
    { 22, KEY_PRTSCR }, { 23, KEY_SCRLCK }, { 21, KEY_PAUSE },
    { 98, KEY_NUMLOCK },
    { 46, KEYP_DIVIDE }, { 47, KEYP_MULTIPLY }, { 71, KEYP_MINUS },
    { 125, KEYP_PLUS }, { 90, KEYP_ENTER }, { 50, KEYP_PERIOD },
    { 68, KEYP_7 }, { 69, KEYP_8 }, { 70, KEYP_9 },
    { 91, KEYP_4 }, { 92, KEYP_5 }, { 93, KEYP_6 },
    { 112, KEYP_1 }, { 113, KEYP_2 }, { 114, KEYP_3 }, { 94, KEYP_0 },
};

static int sc_keytab[128];

static int AccelerateMouse(int val);

static boolean I_SunCons_Wanted(void)
{
    if (M_CheckParm("-console") > 0)
    {
        return true;
    }

    return getenv("DISPLAY") == NULL && getenv("SDL_VIDEODRIVER") == NULL;
}

static void SC_RestoreLuts(void)
{
    struct mdi_set_clut c;
    int i;

    for (i = 0; i < 2; ++i)
    {
        if (!sc.lut_saved[i])
        {
            continue;
        }

        c.lut = sc_luts[i];
        c.index = 0;
        c.count = 256;
        c.alpha = sc.lut_a[i];
        c.red = sc.lut_r[i];
        c.green = sc.lut_g[i];
        c.blue = sc.lut_b[i];
        ioctl(sc.fb_fd, MDI_SET_CLUT, &c);
    }
}

// Put the console back the way we found it.  Safe to call more than
// once, and from a signal handler.

static void I_SunCons_Shutdown(void)
{
    if (!sc.active || sc.restored)
    {
        return;
    }

    sc.restored = true;

    if (sc.kbd_set)
    {
        ioctl(sc.kbd_fd, KIOCTRANS, &sc.kbd_old_trans);
        ioctl(sc.kbd_fd, KIOCSDIRECT, &sc.kbd_old_direct);
        sc.kbd_set = false;
    }

    if (sc.ms_set)
    {
        ioctl(sc.ms_fd, VUIDSFORMAT, &sc.ms_old_format);
        sc.ms_set = false;
    }

    // The driver refuses to change resolution while we have the
    // framebuffer mapped.

    I_CG14_VsyncStop();
    SC_SXShutdown();
    SC_FxShutdown();

    if (sc.fb != NULL)
    {
        memset(sc.fb, 0, SC_GAME_W * SC_GAME_H);
        munmap((void *) sc.fb, SC_GAME_W * SC_GAME_H);
        sc.fb = NULL;
    }

    ioctl(sc.fb_fd, MDI_SET_RESOLUTION, &sc_res_normal);
    SC_RestoreLuts();

    if (sc.saved_screen != NULL)
    {
        void *p = mmap(0, SC_NORM_W * SC_NORM_H, PROT_READ | PROT_WRITE,
                       MAP_SHARED, sc.fb_fd, 0);

        if (p != MAP_FAILED)
        {
            memcpy(p, sc.saved_screen, SC_NORM_W * SC_NORM_H);
            munmap(p, SC_NORM_W * SC_NORM_H);
        }
    }
}

static void SC_SignalHandler(int sig)
{
    I_SunCons_Shutdown();
    signal(sig, SIG_DFL);
    kill(getpid(), sig);
    _exit(1);
}

static void SC_InstallSignals(void)
{
    static const int sigs[] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT,
                                SIGTERM, SIGINT, SIGHUP, SIGQUIT, SIGPIPE };
    unsigned int i;

    for (i = 0; i < sizeof(sigs) / sizeof(*sigs); ++i)
    {
        signal(sigs[i], SC_SignalHandler);
    }

    sc.signals_set = true;
}

static void SC_VsyncCal(void);

static boolean I_SunCons_Init(void)
{
    struct mdi_cfginfo cfg;
    struct mdi_set_clut c;
    void *p;
    unsigned int i;
    int v;

    sc.fb_fd = open("/dev/fb", O_RDWR);

    if (sc.fb_fd < 0)
    {
        printf("I_SunCons: can't open /dev/fb: %s\n", strerror(errno));
        return false;
    }

    if (ioctl(sc.fb_fd, MDI_GET_CFGINFO, &cfg) < 0
     || cfg.mdi_width != SC_NORM_W || cfg.mdi_height != SC_NORM_H
     || cfg.mdi_mode != 8 || cfg.mdi_pixfreq != SC_NORM_PIXFREQ)
    {
        printf("I_SunCons: framebuffer isn't an 8-bit 1280x1024x76 "
               "cgfourteen console; not touching it.\n");
        close(sc.fb_fd);
        return false;
    }

    // Keep the game's chatter off the console while we own the screen.

    if (isatty(1))
    {
        freopen("/tmp/chocolate-doom.log", "w", stdout);
    }

    if (isatty(2))
    {
        freopen("/tmp/chocolate-doom.log", "a", stderr);
    }

    // Save the console screen and colour tables.

    p = mmap(0, SC_NORM_W * SC_NORM_H, PROT_READ | PROT_WRITE,
             MAP_SHARED, sc.fb_fd, 0);

    if (p != MAP_FAILED)
    {
        sc.saved_screen = malloc(SC_NORM_W * SC_NORM_H);

        if (sc.saved_screen != NULL)
        {
            memcpy(sc.saved_screen, p, SC_NORM_W * SC_NORM_H);
        }

        munmap(p, SC_NORM_W * SC_NORM_H);
    }

    for (i = 0; i < 2; ++i)
    {
        c.lut = sc_luts[i];
        c.index = 0;
        c.count = 256;
        c.alpha = sc.lut_a[i];
        c.red = sc.lut_r[i];
        c.green = sc.lut_g[i];
        c.blue = sc.lut_b[i];
        sc.lut_saved[i] = ioctl(sc.fb_fd, MDI_GET_CLUT, &c) == 0;
    }

    sc.active = true;
    sc.restored = false;
    atexit(I_SunCons_Shutdown);

    // Change resolution.  A failed attempt can still leave the pixel
    // clock changed, so always go through the full restore.

    if (ioctl(sc.fb_fd, MDI_SET_RESOLUTION, &sc_res_game) < 0)
    {
        printf("I_SunCons: can't set 1280x480: %s\n", strerror(errno));
        I_SunCons_Shutdown();
        sc.active = false;
        return false;
    }

    // -noise [n] and -smooth need 32-bit pixels and the SX path.

    {
        int parm = M_CheckParmWithArgs("-noise", 1);

        sc.fx_grain = M_CheckParm("-noise") > 0
                   || getenv("DOOM_NOISE") != NULL;
        sc.fx_smooth = M_CheckParm("-smooth") > 0
                    || getenv("DOOM_SMOOTH") != NULL;
        sc.fx_strength = parm > 0 ? atoi(myargv[parm + 1])
                       : getenv("DOOM_NOISE") != NULL
                         ? atoi(getenv("DOOM_NOISE")) : 0;

        if (sc.fx_strength < 1 || sc.fx_strength > 255)
        {
            sc.fx_strength = 8;
        }

        // Smoothing wins if both are asked for (see i_cg14.h).

        sc.fx_grain = sc.fx_grain && !sc.fx_smooth;

        sc.fx = (sc.fx_grain || sc.fx_smooth)
             && getenv("DOOM_NOSX") == NULL && SC_FxInit();
    }

    if (!sc.fx)
    {
        p = mmap(0, SC_GAME_W * SC_GAME_H, PROT_READ | PROT_WRITE,
                 MAP_SHARED, sc.fb_fd, 0);

        if (p == MAP_FAILED)
        {
            printf("I_SunCons: can't map framebuffer: %s\n",
                   strerror(errno));
            I_SunCons_Shutdown();
            sc.active = false;
            return false;
        }

        sc.fb = (byte *) p;
        memset(sc.fb, 0, SC_GAME_W * SC_GAME_H);
    }

    sc.interlace = getenv("DOOM_INTERLACE") != NULL
                || M_CheckParm("-interlace") > 0;
    sc.full_redraw = true;
    sc.comb = getenv("DOOM_COMB") != NULL || M_CheckParm("-comb") > 0;

    SC_SXInit();

    if (sc.fx && sc.sx_regs == NULL)
    {
        printf("I_SunCons: no SX; grain and smoothing need it.\n");
        I_SunCons_Shutdown();
        sc.active = false;
        return false;
    }

    for (i = 0; i < 256; ++i)
    {
        sc.expand[i] = i * 0x01010101U;
    }

    // Keyboard: raw up/down events, delivered to us and not the console.

    for (i = 0; i < sizeof(sc_keymap) / sizeof(*sc_keymap); ++i)
    {
        sc_keytab[sc_keymap[i].code] = sc_keymap[i].key;
    }

    sc.kbd_fd = open("/dev/kbd", O_RDONLY | O_NONBLOCK);

    if (sc.kbd_fd >= 0
     && ioctl(sc.kbd_fd, KIOCGTRANS, &sc.kbd_old_trans) == 0
     && ioctl(sc.kbd_fd, KIOCGDIRECT, &sc.kbd_old_direct) == 0)
    {
        v = 1;
        ioctl(sc.kbd_fd, KIOCSDIRECT, &v);
        v = TR_UNTRANS_EVENT;
        ioctl(sc.kbd_fd, KIOCTRANS, &v);
        sc.kbd_set = true;
    }
    else
    {
        printf("I_SunCons: no keyboard (/dev/kbd): %s\n", strerror(errno));
    }

    sc.ms_fd = open("/dev/mouse", O_RDONLY | O_NONBLOCK);

    if (sc.ms_fd >= 0 && ioctl(sc.ms_fd, VUIDGFORMAT, &sc.ms_old_format) == 0)
    {
        v = VUID_FIRM_EVENT;
        ioctl(sc.ms_fd, VUIDSFORMAT, &v);
        sc.ms_set = true;
    }

    printf("I_SunCons: running on the console at 1280x480.\n");

    if (M_CheckParm("-vsynccal") > 0)
    {
        SC_VsyncCal();
        I_SunCons_Shutdown();
        exit(0);
    }

    return true;
}

static void I_SunCons_SetPalette(SDL_Color *pal)
{
    static byte a[256], r[256], g[256], b[256];
    struct mdi_set_clut c;
    int i;

    for (i = 0; i < 256; ++i)
    {
        r[i] = pal[i].r;
        g[i] = pal[i].g;
        b[i] = pal[i].b;
    }

    if (sc.fx)
    {
        // Alpha is the weight of the left source (the picture).
        // Table 1: the palette.  Table 2: for smoothing, the palette
        // again (a little brighter if there is grain too), both at
        // half weight; for grain alone, random greys at low weight.

        static byte a2[256], v2[256];
        static boolean greys = false;

        memset(a, sc.fx_smooth ? 128 : 0, 256);
        c.lut = MDI_CLUT1;
        c.index = 0;
        c.count = 256;
        c.alpha = a;
        c.red = r;
        c.green = g;
        c.blue = b;
        ioctl(sc.fb_fd, MDI_SET_CLUT, &c);

        c.lut = MDI_CLUT2;

        if (sc.fx_smooth)
        {
            if (sc.fx_grain)
            {
                for (i = 0; i < 256; ++i)
                {
                    int d = sc.fx_strength;

                    r[i] = r[i] + d > 255 ? 255 : r[i] + d;
                    g[i] = g[i] + d > 255 ? 255 : g[i] + d;
                    b[i] = b[i] + d > 255 ? 255 : b[i] + d;
                }
            }

            ioctl(sc.fb_fd, MDI_SET_CLUT, &c);
        }
        else if (!greys)
        {
            unsigned int seed = 99;

            for (i = 0; i < 256; ++i)
            {
                seed = seed * 1103515245 + 12345;
                v2[i] = (seed >> 16) & 0xff;
                a2[i] = 255 - sc.fx_strength;
            }

            c.alpha = a2;
            c.red = c.green = c.blue = v2;
            ioctl(sc.fb_fd, MDI_SET_CLUT, &c);
            greys = true;
        }

        return;
    }

    for (i = 0; i < 2; ++i)
    {
        c.lut = sc_luts[i];
        c.index = 0;
        c.count = 256;
        c.alpha = a;
        c.red = r;
        c.green = g;
        c.blue = b;
        ioctl(sc.fb_fd, MDI_SET_CLUT, &c);
    }
}

// -vsynccal: find where the beam really is relative to the retrace
// interrupt.  Each screen line in the test area is turned white just
// before the moment we believe the beam reaches it and black again just
// after, so the area only lights up when the belief is right.  The
// assumed offset (in scan lines, the same number DOOM_VSYNC_OFFSET
// takes) is swept and shown as a number at the bottom of the screen.
// Optional arguments: -vsynccal <first> <last> <step>.

#define SC_CAL_X     320        // test area: 640 pixels wide
#define SC_CAL_TOP   20
#define SC_CAL_LINES 380
#define SC_CAL_HALF  6          // lit band is +-6 lines around the beam

static void SC_CalDigits(int value)
{
    // Seven-segment digits, segments a-g as bits 0-6.
    static const byte seg[10] =
        { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
    char text[8];
    int i, x, y;

    for (y = 420; y < 470; ++y)
    {
        memset(sc.fb + y * SC_GAME_W, 0, SC_GAME_W);
    }

    M_snprintf(text, sizeof(text), "%d", value);

    for (i = 0; text[i] != '\0'; ++i)
    {
        int x0 = 500 + i * 60;
        int bits = text[i] == '-' ? 0x40 : seg[text[i] - '0'];
        static const struct { int x, y, w, h; } r[7] =
        {
            { 0, 0, 40, 6 }, { 34, 0, 6, 24 }, { 34, 22, 6, 24 },
            { 0, 40, 40, 6 }, { 0, 22, 6, 24 }, { 0, 0, 6, 24 },
            { 0, 20, 40, 6 },
        };
        int s;

        for (s = 0; s < 7; ++s)
        {
            if (bits & (1 << s))
            {
                for (y = 0; y < r[s].h; ++y)
                {
                    x = x0 + r[s].x;
                    memset(sc.fb + (422 + r[s].y + y) * SC_GAME_W + x, 2,
                           r[s].w);
                }
            }
        }
    }
}

static void SC_VsyncCal(void)
{
    static SDL_Color pal[256];
    volatile struct sx_register_address *sx = sc.sx_regs;
    int first = -70, last = 70, step = 2;
    int p = M_CheckParm("-vsynccal");
    int off, i, y, x;

    if (p > 0 && p + 3 < myargc)
    {
        first = atoi(myargv[p + 1]);
        last = atoi(myargv[p + 2]);
        step = atoi(myargv[p + 3]);

        if (step < 1)
        {
            step = 1;
        }
    }

    if (sx == NULL)
    {
        printf("I_SunCons: calibration needs the SX accelerator.\n");
        return;
    }

    I_CG14_VsyncStart();

    if (vs.state != 1)
    {
        printf("I_SunCons: can't watch the vertical retrace.\n");
        return;
    }

    pal[1].r = pal[1].g = pal[1].b = 255;
    pal[2].r = 255; pal[2].g = 200; pal[2].b = 0;
    I_SunCons_SetPalette(pal);
    memset(sc.fb, 0, SC_GAME_W * SC_GAME_H);

    for (i = 0; i < 32; ++i)
    {
        sx->s_q_regfile[8 + i] = 0x01010101;
        sx->s_q_regfile[40 + i] = 0;
    }

    // Let the retrace tracking settle.

    for (i = 0; i < 300 && vs.samples < 150; ++i)
    {
        usleep(20000);
    }

    for (off = first; off <= last; off += step)
    {
        int refresh;

        SC_CalDigits(off);

        for (refresh = 0; refresh < 45; ++refresh)
        {
            hrtime_t phase, period, line, base, now;
            byte *d = sc.sx_fb + SC_CAL_TOP * SC_GAME_W + SC_CAL_X;

            pthread_mutex_lock(&vs.lock);
            phase = vs.phase;
            period = vs.period;
            pthread_mutex_unlock(&vs.lock);

            line = period / 525;
            now = gethrtime();

            // When the beam is next at the first line of the test area.

            base = phase + (34 + SC_CAL_TOP + off - SC_CAL_HALF) * line;
            base += ((now - base) / period + 1) * period;

            for (y = 0; y < SC_CAL_LINES + 2 * SC_CAL_HALF; ++y)
            {
                hrtime_t t = base + y * line;

                while (gethrtime() < t)
                {
                }

                if (y < SC_CAL_LINES)
                {
                    for (x = 0; x < 640; x += 128)
                    {
                        CG14_SXMem(d + y * SC_GAME_W + x,
                                   CG14_SX_ST(8, 31, 0));
                    }
                }

                if (y >= 2 * SC_CAL_HALF)
                {
                    for (x = 0; x < 640; x += 128)
                    {
                        CG14_SXMem(d + (y - 2 * SC_CAL_HALF) * SC_GAME_W + x,
                                   CG14_SX_ST(40, 31, 0));
                    }
                }
            }
        }
    }

    while (sx->s_csr & CG14_SX_BUSY)
    {
    }

    printf("I_SunCons: calibration sweep %d..%d done, period %lld ns.\n",
           first, last, (long long) vs.period);
}

// Draw the 320x200 screen 4x wide and 2x tall, centred vertically.
// Rows that haven't changed since the last frame are skipped.
//
// The cgfourteen's video memory costs about the same per store
// whatever the width of the store, so everything is written as 64-bit
// words: eight screen bytes (two Doom pixels) at a time.  This is
// twice as fast as memcpy().

// SX version: changed rows are copied to the uncached staging buffer,
// then SX loads 32 pixels at a time, widens each to four bytes and
// stores them as 32 longs to one or both screen rows.  With
// interlacing, alternate frames write alternate screen rows; a row
// that then stops changing gets its other half filled in next frame.

static void SC_SXBlit(byte *src)
{
    volatile struct sx_register_address *sx = sc.sx_regs;
    byte *prev = sc.prev;
    byte *stage = sc.sx_stage;
    byte *s = sc.sx_stageview;
    byte *d = sc.sx_fb + ((SC_GAME_H - SCREENHEIGHT * 2) / 2) * SC_GAME_W;
    int field = sc.field++ & 1;
    int x, y;

    for (y = 0; y < SCREENHEIGHT; ++y)
    {
        boolean changed = sc.full_redraw
                       || memcmp(src, prev, SCREENWIDTH) != 0;
        boolean row0 = false, row1 = false;

        if (changed)
        {
            memcpy(prev, src, SCREENWIDTH);

            if (((unsigned long) src & 7) == 0)
            {
                uint64_t *o = (uint64_t *) stage;
                uint64_t *g = (uint64_t *) src;

                for (x = 0; x < SCREENWIDTH / 8; ++x)
                {
                    o[x] = g[x];
                }
            }
            else
            {
                memcpy(stage, src, SCREENWIDTH);
            }

            if (sc.interlace && !sc.full_redraw)
            {
                row0 = field == 0;
                row1 = field == 1;
                sc.pending[y] = 1 + !field;   // 1 + the row still stale
            }
            else
            {
                row0 = row1 = true;
                sc.pending[y] = 0;
            }
        }
        else if (sc.pending[y] != 0)
        {
            row0 = sc.pending[y] == 1;
            row1 = sc.pending[y] == 2;
            sc.pending[y] = 0;
        }

        sc.row_time[y] = 0;

        if (row0 || row1)
        {
            if (vs.state == 1)
            {
                sc.row_time[y] = gethrtime();
            }

            for (x = 0; sc.comb && x < SCREENWIDTH; x += 32)
            {
                // The screen is twice as wide as it needs to be, so it
                // can hold two pictures in alternate columns: this one
                // and itself moved half a game pixel to the right.
                // That comes to A A A A -> A p A A, p being the pixel
                // to the left.  R9.. = this chunk, R8 = the one before.

                CG14_SXMem(s + (x > 0 ? x - 1 : 0), CG14_SX_LDB(8, 0, 0));
                CG14_SXMem(s + x, CG14_SX_LDB(9, 31, 0));
                sx->s_iq = CG14_SX_SLLI(9, 8, 41, 15);
                sx->s_iq = CG14_SX_SLLI(25, 8, 57, 15);
                sx->s_iq = CG14_SX_ORV(9, 41, 41, 15);
                sx->s_iq = CG14_SX_ORV(25, 57, 57, 15);
                sx->s_iq = CG14_SX_SLLI(9, 24, 73, 15);
                sx->s_iq = CG14_SX_SLLI(25, 24, 89, 15);
                sx->s_iq = CG14_SX_ORV(41, 73, 73, 15);
                sx->s_iq = CG14_SX_ORV(57, 89, 89, 15);
                sx->s_iq = CG14_SX_SLLI(8, 16, 41, 15);
                sx->s_iq = CG14_SX_SLLI(24, 16, 57, 15);
                sx->s_iq = CG14_SX_ORV(41, 73, 73, 15);
                sx->s_iq = CG14_SX_ORV(57, 89, 89, 15);

                if (row0)
                {
                    CG14_SXMem(d + 4 * x, CG14_SX_ST(73, 31, 0));
                }

                if (row1)
                {
                    CG14_SXMem(d + 4 * x + SC_GAME_W,
                               CG14_SX_ST(73, 31, 0));
                }

                if (sc.sx_gp != NULL)
                {
                    byte *gd = sc.sx_gp + (d - sc.sx_fb) + 4 * x;

                    if (y == 0)
                    {
                        CG14_SXMem(gd, CG14_SX_ST(73, 31, 0));
                    }

                    if (y < SCREENHEIGHT - 1)
                    {
                        CG14_SXMem(gd + 2 * SC_GAME_W,
                                   CG14_SX_ST(73, 31, 0));
                    }
                }
            }

            for (x = 0; !sc.comb && x < SCREENWIDTH; x += 32)
            {
                CG14_SXMem(s + x, CG14_SX_LDB(8, 31, 0));
                sx->s_iq = CG14_SX_SLLI(8, 8, 40, 15);
                sx->s_iq = CG14_SX_SLLI(24, 8, 56, 15);
                sx->s_iq = CG14_SX_ORV(8, 40, 40, 15);
                sx->s_iq = CG14_SX_ORV(24, 56, 56, 15);
                sx->s_iq = CG14_SX_SLLI(40, 16, 72, 15);
                sx->s_iq = CG14_SX_SLLI(56, 16, 88, 15);
                sx->s_iq = CG14_SX_ORV(40, 72, 72, 15);
                sx->s_iq = CG14_SX_ORV(56, 88, 88, 15);

                if (row0)
                {
                    CG14_SXMem(d + 4 * x, CG14_SX_ST(72, 31, 0));
                }

                if (row1)
                {
                    CG14_SXMem(d + 4 * x + SC_GAME_W,
                               CG14_SX_ST(72, 31, 0));
                }

                // -smooth: the second copy, in the green plane, one
                // screen row further down (half a game pixel; a screen
                // pixel sideways would be a quarter of one, too little
                // to be worth a second set of registers).

                if (sc.sx_gp != NULL)
                {
                    byte *gd = sc.sx_gp + (d - sc.sx_fb) + 4 * x;

                    if (y == 0)
                    {
                        CG14_SXMem(gd, CG14_SX_ST(72, 31, 0));
                    }

                    if (y < SCREENHEIGHT - 1)
                    {
                        CG14_SXMem(gd + 2 * SC_GAME_W,
                                   CG14_SX_ST(72, 31, 0));
                    }
                }
            }
        }

        src += SCREENWIDTH;
        prev += SCREENWIDTH;
        stage += SCREENWIDTH;
        s += SCREENWIDTH;
        d += SC_GAME_W * 2;
    }

    while (sx->s_csr & CG14_SX_BUSY)
    {
    }

    // Keep the grain alive: a few rows get new numbers each frame.

    if (sc.fx && sc.fx_grain)
    {
        for (x = 0; x < 4; ++x)
        {
            sc.fx_seed = sc.fx_seed * 1103515245 + 12345;
            SC_FxNoiseRow((sc.fx_seed >> 16) % SC_PIC_H);
        }
    }
}

static void I_SunCons_Blit(byte *src)
{
    byte *dest;
    byte *prev;
    int x, y;

    if (!sc.signals_set)
    {
        // Done here and not at init so that we come after SDL's own
        // signal handlers.

        SC_InstallSignals();
    }

    if (sc.sx_regs != NULL)
    {
        hrtime_t t0;

        // 1280x480 mode: 525 lines in all.  Calibrated with -vsynccal:
        // the beam reaches screen line 0 34 lines after the retrace
        // interrupt, i.e. the interrupt comes at the start of the sync
        // pulse (2 lines of sync + 33 of back porch).

        // The audio thread is kept out while we race the beam: being
        // preempted for a few ms in mid-copy is what lets it catch us.

        boolean lock;

        lock = I_CG14_VsyncWait((SC_GAME_H - SCREENHEIGHT * 2) / 2,
                                SCREENHEIGHT * 2, 34, 525, sc.copy_ns);

        t0 = gethrtime();
        SC_SXBlit(src);
        sc.copy_ns = gethrtime() - t0;

        if (lock)
        {
            // Hand the CPU straight to the audio thread if it has been
            // waiting for us; otherwise it may not get to run before
            // we take the lock again.

            SDL_SS20_AudioRelease();
            ++prof_lk_n;
            prof_lk_hold_sum += sc.copy_ns;
            if (sc.copy_ns > prof_lk_hold_max) prof_lk_hold_max = sc.copy_ns;
        }

        I_CG14_VsyncCheck((SC_GAME_H - SCREENHEIGHT * 2) / 2, 2, 34, 525,
                          sc.row_time, SCREENHEIGHT);
        sc.full_redraw = false;
        return;
    }

    dest = sc.fb + ((SC_GAME_H - SCREENHEIGHT * 2) / 2) * SC_GAME_W;
    prev = sc.prev;

    for (y = 0; y < SCREENHEIGHT; ++y)
    {
        if (sc.full_redraw || memcmp(src, prev, SCREENWIDTH) != 0)
        {
            uint64_t *d1 = (uint64_t *) dest;
            uint64_t *d2 = (uint64_t *) (dest + SC_GAME_W);

            memcpy(prev, src, SCREENWIDTH);

            for (x = 0; x < SCREENWIDTH; x += 2)
            {
                uint64_t v = ((uint64_t) sc.expand[src[x]] << 32)
                           | sc.expand[src[x + 1]];

                *d1++ = v;
                *d2++ = v;
            }
        }

        src += SCREENWIDTH;
        prev += SCREENWIDTH;
        dest += SC_GAME_W * 2;
    }

    sc.full_redraw = false;
}

static int SC_Shifted(int c)
{
    static const char from[] = "`1234567890-=[]\\;',./";
    static const char to[]   = "~!@#$%^&*()_+{}|:\"<>?";
    const char *p;

    if (c >= 'a' && c <= 'z')
    {
        return c - 'a' + 'A';
    }

    if (c > 0 && c < 128 && (p = strchr(from, c)) != NULL)
    {
        return to[p - from];
    }

    return c;
}

static void I_SunCons_PollInput(boolean want_mouse, boolean no_vert)
{
    Firm_event fe[32];
    event_t ev;
    int n, i, key;
    int dx = 0, dy = 0;
    boolean mouse_event = false;

    if (sc.kbd_set)
    {
        while ((n = read(sc.kbd_fd, fe, sizeof(fe))) > 0)
        {
            n /= sizeof(Firm_event);

            for (i = 0; i < n; ++i)
            {
                if (fe[i].id >= 128)
                {
                    continue;
                }

                key = sc_keytab[fe[i].id];

                if (key == 0)
                {
                    continue;
                }

                if (key == KEY_RSHIFT)
                {
                    sc.shift_down = fe[i].value != VKEY_UP;
                }

                if (fe[i].value == VKEY_UP)
                {
                    ev.type = ev_keyup;
                    ev.data1 = key;
                    ev.data2 = 0;
                }
                else
                {
                    ev.type = ev_keydown;
                    ev.data1 = key;
                    ev.data2 = sc.shift_down ? SC_Shifted(key) : key;
                }

                ev.data3 = 0;
                D_PostEvent(&ev);
            }
        }
    }

    if (sc.ms_set)
    {
        while ((n = read(sc.ms_fd, fe, sizeof(fe))) > 0)
        {
            n /= sizeof(Firm_event);

            for (i = 0; i < n; ++i)
            {
                int bit = 0;

                switch (fe[i].id)
                {
                    case LOC_X_DELTA:
                        dx += fe[i].value;
                        break;

                    case LOC_Y_DELTA:       // positive is away from you
                        dy += fe[i].value;
                        break;

                    case BUT(1):            // left
                        bit = 1;
                        break;

                    case BUT(2):            // middle
                        bit = 4;
                        break;

                    case BUT(3):            // right
                        bit = 2;
                        break;

                    default:
                        break;
                }

                if (bit != 0)
                {
                    if (fe[i].value == VKEY_UP)
                    {
                        sc.buttons &= ~bit;
                    }
                    else
                    {
                        sc.buttons |= bit;
                    }

                    mouse_event = true;
                }
            }
        }

        if (want_mouse && (mouse_event || dx != 0 || dy != 0))
        {
            ev.type = ev_mouse;
            ev.data1 = sc.buttons;
            ev.data2 = AccelerateMouse(dx);
            ev.data3 = no_vert ? 0 : AccelerateMouse(dy);
            D_PostEvent(&ev);
        }
    }
}

#endif /* __sun && __sparc */

#endif /* #ifndef I_SUNCONS_H */
