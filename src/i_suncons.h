//
// SPARC port: run on the bare Solaris console, without X.
//
//  * Video: the cgfourteen is switched to a 1280x400 mode with the
//    VGA text mode's sync rates (54MHz pixel clock, the slowest the
//    driver will accept), and Doom's 320x200 screen is drawn 4x wide
//    and 2x tall, filling it; or to 1280x480, with the picture made a
//    fifth taller.  For smoothing the board is also put in
//    32-bit pixel mode.  The drawing itself is in i_sparc_draw.h,
//    shared with the X window code; the settings are in i_sparc_opt.h.
//    A cgsix can't change its resolution: there the picture is drawn
//    3x in the middle of the screen as it is, with no effects.
//  * Input: raw up/down events from /dev/kbd, and deltas from
//    /dev/mouse.
//  * Everything is put back on exit: resolution, pixel mode, colour
//    tables, screen contents, keyboard and mouse modes.
//
// Used when there is no DISPLAY (and SDL_VIDEODRIVER isn't set), or
// when -console is given.  SDL's dummy video driver is used underneath
// so the rest of i_video.c carries on as normal.
//
// Included by i_sparc.h only.
//

#ifndef I_SUNCONS_H
#define I_SUNCONS_H

#define SC_NORM_W 1280
#define SC_NORM_H 1024
#define SC_NORM_PIXFREQ 135000000

#define SC_GAME_W 1280
#define SC_GAME_H (sc.lines)     // 400 or 480: see sc_res_game
#define SC_GAME_LEN (SC_GAME_W * SC_GAME_H)

// Where the picture goes on the screen: all over it.

#define SC_PIC_XS 4
#define SC_PIC_YS 2

// The console's normal mode, as the PROM sets it up (1280x1024x76).

static struct mdi_set_resolution sc_res_normal =
    { 135000000, 81130, 32, 64, 288, 1280, 384, 76, 2, 8, 32, 1024, 42 };

// 1280x400 at 31.5kHz / 70Hz, the sync rates of the VGA text mode:
// the picture fills the screen.  (54 MHz is the slowest pixel clock
// there is, so the line can't be filled as far as VGA fills it, and
// a narrow band is left at each side.)

static struct mdi_set_resolution sc_res_game =
    { 54000000, 31469, 80, 208, 148, 1280, 436, 70, 12, 2, 35, 400, 49 };

// 1280x480 at about 32.5kHz / 62Hz (sparc_console_lines 480): more
// lines, and the picture is made a fifth taller to fill them, which
// costs a fifth more copying.

static struct mdi_set_resolution sc_res_game480 =
    { 54000000, 32452, 32, 192, 160, 1280, 384, 62, 10, 2, 33, 480, 45 };

static const int sc_luts[2] = { MDI_CLUT1, MDI_CLUT2 };

static struct
{
    boolean active;         // console mode in use
    boolean restored;       // everything already put back
    boolean signals_set;

    int fb_fd;
    byte *fb;               // the plane the picture is drawn in: the
                            // 8-bit screen, or the blue plane
    byte *xp, *gp;          // X and green planes, in 32-bit mode
    boolean mode32;
    boolean cg6;            // a cgsix, not a cgfourteen
    int cg6_w, cg6_h;
    byte cg6_r[256], cg6_g[256], cg6_b[256];    // its colours as found
    boolean cg6_cmap_saved;
    sparc_target_t target;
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

    hrtime_t copy_ns;
    int lines;              // visible lines in the game's mode
    int blank;              // lines from the retrace interrupt to line 0
    int total;              // lines in a whole refresh
} sc;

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

// Map the screen: in 32-bit mode the three planes we use, otherwise
// the 8-bit framebuffer.  Returns false if it can't be mapped.

static boolean SC_MapScreen(void)
{
    void *b, *x = MAP_FAILED, *g = MAP_FAILED, *r;

    if (sc.mode32)
    {
        b = mmap(0, SC_GAME_LEN, PROT_READ | PROT_WRITE, MAP_SHARED,
                 sc.fb_fd, MDI_PLANAR_B32_MAP);
        x = mmap(0, SC_GAME_LEN, PROT_READ | PROT_WRITE, MAP_SHARED,
                 sc.fb_fd, MDI_PLANAR_X32_MAP);
        g = mmap(0, SC_GAME_LEN, PROT_READ | PROT_WRITE, MAP_SHARED,
                 sc.fb_fd, MDI_PLANAR_G32_MAP);
        r = mmap(0, SC_GAME_LEN, PROT_READ | PROT_WRITE, MAP_SHARED,
                 sc.fb_fd, MDI_PLANAR_R32_MAP);

        // The red plane is only cleared.

        if (r != MAP_FAILED)
        {
            memset(r, 0, SC_GAME_LEN);
            munmap(r, SC_GAME_LEN);
        }

        if (b == MAP_FAILED || x == MAP_FAILED || g == MAP_FAILED
         || r == MAP_FAILED)
        {
            if (b != MAP_FAILED) munmap(b, SC_GAME_LEN);
            if (x != MAP_FAILED) munmap(x, SC_GAME_LEN);
            if (g != MAP_FAILED) munmap(g, SC_GAME_LEN);
            return false;
        }

        // X bytes of 0: X look-up entry 0, the picture alone.

        memset(x, 0, SC_GAME_LEN);
        memset(g, 0, SC_GAME_LEN);
        sc.xp = (byte *) x;
        sc.gp = (byte *) g;
    }
    else
    {
        b = mmap(0, SC_GAME_LEN, PROT_READ | PROT_WRITE, MAP_SHARED,
                 sc.fb_fd, 0);

        if (b == MAP_FAILED)
        {
            return false;
        }
    }

    memset(b, 0, SC_GAME_LEN);
    sc.fb = (byte *) b;

    return true;
}

static void SC_UnmapScreen(void)
{
    if (sc.xp != NULL)
    {
        memset(sc.xp, 0, SC_GAME_LEN);
        munmap((void *) sc.xp, SC_GAME_LEN);
        sc.xp = NULL;
    }

    if (sc.gp != NULL)
    {
        memset(sc.gp, 0, SC_GAME_LEN);
        munmap((void *) sc.gp, SC_GAME_LEN);
        sc.gp = NULL;
    }

    if (sc.fb != NULL)
    {
        memset(sc.fb, 0, SC_GAME_LEN);
        munmap((void *) sc.fb, SC_GAME_LEN);
        sc.fb = NULL;
    }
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

// A cgsix console: the screen stays in the mode it is in, and the
// picture goes in the middle of it at three times its size.

#define SC_CG6_SCALE 3

static void I_SunCons_Shutdown(void);

static void SC_CG6Colours(byte *r, byte *g, byte *b)
{
    struct fbcmap cm;

    cm.index = 0;
    cm.count = 256;
    cm.red = r;
    cm.green = g;
    cm.blue = b;
    ioctl(sc.fb_fd, FBIOPUTCMAP, &cm);
}

static void SC_CG6Restore(void)
{
    size_t len = (size_t) sc.cg6_w * sc.cg6_h;

    if (sc.fb != NULL)
    {
        if (sparcgx.fbc != NULL)
        {
            SPARC_GXWait();
        }

        if (sc.saved_screen != NULL)
        {
            memcpy(sc.fb, sc.saved_screen, len);
        }
        else
        {
            memset(sc.fb, 0, len);
        }
    }

    if (sc.cg6_cmap_saved)
    {
        SC_CG6Colours(sc.cg6_r, sc.cg6_g, sc.cg6_b);
    }
}

static boolean SC_CG6Init(void)
{
    static byte zero[256];
    struct fbgattr ga;
    struct fbcmap cm;
    size_t len;
    void *p, *r;

    if (ioctl(sc.fb_fd, FBIOGATTR, &ga) < 0
     || ga.real_type != FBTYPE_SUNFAST_COLOR || ga.fbtype.fb_depth != 8
     || ga.fbtype.fb_width < SCREENWIDTH * SC_CG6_SCALE
     || ga.fbtype.fb_height < SCREENHEIGHT * SC_CG6_SCALE)
    {
        return false;
    }

    sc.cg6_w = ga.fbtype.fb_width;
    sc.cg6_h = ga.fbtype.fb_height;
    len = (size_t) sc.cg6_w * sc.cg6_h;

    p = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, sc.fb_fd,
             CG6_VADDR_COLOR);

    if (p == MAP_FAILED)
    {
        return false;
    }

    sc.fb = (byte *) p;
    sc.saved_screen = malloc(len);

    if (sc.saved_screen != NULL)
    {
        memcpy(sc.saved_screen, sc.fb, len);
    }

    cm.index = 0;
    cm.count = 256;
    cm.red = sc.cg6_r;
    cm.green = sc.cg6_g;
    cm.blue = sc.cg6_b;
    sc.cg6_cmap_saved = ioctl(sc.fb_fd, FBIOGETCMAP, &cm) == 0;

    sc.cg6 = true;
    sc.active = true;
    sc.restored = false;
    atexit(I_SunCons_Shutdown);

    // Black until the game sets its palette.

    SC_CG6Colours(zero, zero, zero);
    memset(sc.fb, 0, len);

    // The accelerator, for copying rows.

    if (SPARC_Settings()->sx)
    {
        r = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, sc.fb_fd,
                 CG6_VADDR_FBC);

        if (r != MAP_FAILED)
        {
            sparcgx.fbc = (volatile unsigned int *) r;
            sparcgx.fb = sc.fb;
            sparcgx.w = sc.cg6_w;
            sparcgx.h = sc.cg6_h;
        }
    }

    // The standard 1152x900 mode has 937 lines in all, 35 of them
    // between the start of the sync pulse and the first one shown;
    // only tear avoidance cares.

    sc.lines = sc.cg6_h;
    sc.blank = 35;
    sc.total = sc.cg6_h + 37;

    sc.target.fd = -1;
    sc.target.pic = sc.fb;
    sc.target.xpl = NULL;
    sc.target.gpl = NULL;
    sc.target.pitch = sc.cg6_w;
    sc.target.lines = sc.cg6_h;
    sc.target.xs = SC_CG6_SCALE;
    sc.target.ys = SC_CG6_SCALE;
    sc.target.px = ((sc.cg6_w - SCREENWIDTH * SC_CG6_SCALE) / 2) & ~7;
    sc.target.py = (sc.cg6_h - SCREENHEIGHT * SC_CG6_SCALE) / 2;
    sc.target.tall = false;
    sc.target.vx0 = 0;
    sc.target.vy0 = 0;
    sc.target.vx1 = sc.cg6_w;
    sc.target.vy1 = sc.cg6_h;
    sc.target.own_tables = true;

    return true;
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

    I_CG14_VsyncStop();

    if (sc.cg6)
    {
        SC_CG6Restore();
        return;
    }

    SPARC_FxShutdown();

    // The driver refuses to change resolution while we have the
    // framebuffer mapped.

    SPARC_SXDropViews();
    SC_UnmapScreen();

    if (sc.mode32)
    {
        SC_PixelMode(MDI_8_PIX);
        sc.mode32 = false;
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

static void SC_OpenInput(void)
{
    unsigned int i;
    int v;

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
}

static void SC_VsyncCal(void);

static boolean I_SunCons_Init(void)
{
    struct mdi_set_resolution *res = &sc_res_game;
    struct mdi_cfginfo cfg;
    struct mdi_set_clut c;
    boolean cg14;
    void *p;
    unsigned int i;

    if (SPARC_Settings()->console_lines == 480)
    {
        res = &sc_res_game480;
    }

    // The retrace interrupt comes at the start of the sync pulse.

    sc.lines = res->vvistime;
    sc.blank = res->vsync + res->vbporch - 1;
    sc.total = res->vvistime + res->vblanking;

    sc.fb_fd = open("/dev/fb", O_RDWR);

    if (sc.fb_fd < 0)
    {
        printf("I_SunCons: can't open /dev/fb: %s\n", strerror(errno));
        return false;
    }

    cg14 = ioctl(sc.fb_fd, MDI_GET_CFGINFO, &cfg) == 0;

    if (cg14 ? cfg.mdi_width != SC_NORM_W || cfg.mdi_height != SC_NORM_H
               || cfg.mdi_mode != 8 || cfg.mdi_pixfreq != SC_NORM_PIXFREQ
             : !SC_CG6Init())
    {
        printf("I_SunCons: framebuffer isn't an 8-bit 1280x1024x76 "
               "cgfourteen console or a cgsix; not touching it.\n");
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

    if (sc.cg6)
    {
        SPARC_Options();
        SC_OpenInput();
        printf("I_SunCons: running on the console, %dx%d in the middle "
               "of a %dx%d cgsix%s.\n", SCREENWIDTH * SC_CG6_SCALE,
               SCREENHEIGHT * SC_CG6_SCALE, sc.cg6_w, sc.cg6_h,
               sparcgx.fbc != NULL ? ", with the GX accelerator" : "");
        return true;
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

    if (ioctl(sc.fb_fd, MDI_SET_RESOLUTION, res) < 0)
    {
        printf("I_SunCons: can't set 1280x%d: %s\n", sc.lines,
               strerror(errno));
        I_SunCons_Shutdown();
        sc.active = false;
        return false;
    }

    // Smoothing needs 32-bit pixels, and SX to draw with.

    SPARC_Options();

    // (The calibration screen draws for itself, in 8-bit mode.)

    sc.mode32 = sparcopt.fx != SPARC_FX_NONE && SPARC_SXInit()
             && M_CheckParm("-vsynccal") <= 0
             && SC_PixelMode(MDI_32_PIX);

    if (!SC_MapScreen())
    {
        printf("I_SunCons: can't map framebuffer: %s\n", strerror(errno));
        I_SunCons_Shutdown();
        sc.active = false;
        return false;
    }

    sc.target.fd = sc.fb_fd;
    sc.target.pic = sc.fb;
    sc.target.xpl = sc.xp;
    sc.target.gpl = sc.gp;
    sc.target.pitch = SC_GAME_W;
    sc.target.lines = SC_GAME_H;
    sc.target.px = 0;
    sc.target.py = 0;
    sc.target.xs = SC_PIC_XS;
    sc.target.ys = SC_PIC_YS;
    sc.target.tall = sc.lines == 480;
    sc.target.vx0 = 0;
    sc.target.vy0 = 0;
    sc.target.vx1 = SC_GAME_W;
    sc.target.vy1 = SC_GAME_H;
    sc.target.own_tables = true;

    SC_OpenInput();

    printf("I_SunCons: running on the console at 1280x%d, %d-bit "
           "pixels.\n", sc.lines, sc.mode32 ? 32 : 8);

    if (M_CheckParm("-vsynccal") > 0)
    {
        SC_VsyncCal();
        I_SunCons_Shutdown();
        exit(0);
    }

    // Colour 0 is white in the console's own table, and it can be some
    // seconds before the game sets its palette: go black until then.

    {
        static byte zero[256];
        struct mdi_set_clut k;

        for (i = 0; i < (sc.mode32 ? 1 : 2); ++i)
        {
            k.lut = sc_luts[i];
            k.index = 0;
            k.count = 256;
            k.alpha = zero;
            k.red = zero;
            k.green = zero;
            k.blue = zero;
            ioctl(sc.fb_fd, MDI_SET_CLUT, &k);
        }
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

    if (sc.cg6)
    {
        SC_CG6Colours(r, g, b);
        return;
    }

    // In 32-bit mode table 2 belongs to the effects.

    for (i = 0; i < (sc.mode32 ? 1 : 2); ++i)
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

    SPARC_FxPalette(r, g, b);
}

// -vsynccal: find where the beam really is relative to the retrace
// interrupt.  Each screen line in the test area is turned white just
// before the moment we believe the beam reaches it and black again just
// after, so the area only lights up when the belief is right.  The
// assumed offset (in scan lines, the same number sparc_vsync_offset
// takes) is shown as a number to the right of the test area.  The left
// and right arrow keys move it by one, down and up by ten; Enter saves
// it as sparc_vsync_offset and Escape leaves without saving.  With
// arguments, -vsynccal <first> <last> <step>, it sweeps by itself.

#define SC_CAL_X     320        // test area: 640 pixels wide
#define SC_CAL_TOP   20
#define SC_CAL_LINES 360
// The lit band is this many lines either side of the beam.  24 lines
// are 760 microseconds: the 100Hz clock interrupt, and the threads it
// wakes, hold the program up for between 220 and 700 each time, and
// with a narrower band each of those shows as a black bar that drifts
// up the screen.

#define SC_CAL_HALF  24

static void SC_CalDigits(int value)
{
    // Seven-segment digits, segments a-g as bits 0-6.
    static const byte seg[10] =
        { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
    char text[8];
    int top = sc.lines / 2 - 23;    // beside the test area, half way down
    int i, x, y;

    for (y = top - 2; y < top + 48; ++y)
    {
        memset(sc.fb + y * SC_GAME_W + 1000, 0, SC_GAME_W - 1000);
    }

    M_snprintf(text, sizeof(text), "%d", value);

    for (i = 0; text[i] != '\0'; ++i)
    {
        int x0 = 1020 + i * 60;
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
                    memset(sc.fb + (top + r[s].y + y) * SC_GAME_W + x, 2,
                           r[s].w);
                }
            }
        }
    }
}

static void SC_VsyncCal(void)
{
    static SDL_Color pal[256];
    volatile struct sx_register_address *sx = sparcsx.regs;
    byte *sx_fb;
    int first = -70, last = 70, step = 2;
    int p = M_CheckParm("-vsynccal");
    boolean sweep = false, done = false, save = false;
    int shown = 100000;
    int off, i, y, x;

    if (p > 0 && p + 3 < myargc)
    {
        sweep = true;
        first = atoi(myargv[p + 1]);
        last = atoi(myargv[p + 2]);
        step = atoi(myargv[p + 3]);

        if (step < 1)
        {
            step = 1;
        }
    }

    sx_fb = SPARC_SXInit() ? SPARC_SXView(sc.fb, SC_GAME_LEN) : NULL;
    sx = sparcsx.regs;

    if (sx_fb == NULL)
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

    // Keep the sound thread quiet meanwhile.

    SDL_PauseAudio(1);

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

    off = sweep ? first : SPARC_Settings()->vsync_offset;

    while (!done)
    {
        int refresh;

        // (Drawing the number takes a couple of milliseconds: only
        // when it changes.)

        if (off != shown)
        {
            SC_CalDigits(off);
            shown = off;
        }

        for (refresh = 0; refresh < (sweep ? 45 : 5); ++refresh)
        {
            hrtime_t phase, period, line, base, now;
            byte *d = sx_fb + SC_CAL_TOP * SC_GAME_W + SC_CAL_X;

            pthread_mutex_lock(&vs.lock);
            phase = vs.phase;
            period = vs.period;
            pthread_mutex_unlock(&vs.lock);

            line = period / sc.total;
            now = gethrtime();

            // When the beam is next at the first line of the test area.

            base = phase + (sc.blank + SC_CAL_TOP + off - SC_CAL_HALF) * line;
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
                        SPARC_SXMem(d + y * SC_GAME_W + x,
                                   SPARC_SX_ST(8, 31));
                    }
                }

                if (y >= 2 * SC_CAL_HALF)
                {
                    for (x = 0; x < 640; x += 128)
                    {
                        SPARC_SXMem(d + (y - 2 * SC_CAL_HALF) * SC_GAME_W + x,
                                   SPARC_SX_ST(40, 31));
                    }
                }
            }
        }

        if (sweep)
        {
            off += step;
            done = off > last;
        }
        else
        {
            // Left and right move the offset by one line, down and up
            // by ten; Enter keeps it, Escape doesn't.

            Firm_event fe[16];
            int n;

            while (sc.kbd_set && (n = read(sc.kbd_fd, fe, sizeof(fe))) > 0)
            {
                for (i = 0; i < n / (int) sizeof(Firm_event); ++i)
                {
                    if (fe[i].id >= 128 || fe[i].value == VKEY_UP)
                    {
                        continue;
                    }

                    switch (sc_keytab[fe[i].id])
                    {
                        case KEY_LEFTARROW:  off -= 1;  break;
                        case KEY_RIGHTARROW: off += 1;  break;
                        case KEY_DOWNARROW:  off -= 10; break;
                        case KEY_UPARROW:    off += 10; break;
                        case KEY_ENTER:      save = true;
                        case KEY_ESCAPE:     done = true; break;
                        default:             break;
                    }
                }
            }

            if (off < -999) off = -999;
            if (off > 999) off = 999;

            if (!sc.kbd_set)
            {
                done = true;
            }
        }
    }

    while (sx->s_csr & SPARC_SX_BUSY)
    {
    }

    if (sweep)
    {
        printf("I_SunCons: calibration sweep %d..%d done, period %lld "
               "ns.\n", first, last, (long long) vs.period);
    }
    else if (save)
    {
        sparccfg.vsync_offset = off;
        M_SaveDefaults();
        printf("I_SunCons: sparc_vsync_offset %d saved.\n", off);
    }
    else
    {
        printf("I_SunCons: calibration left at offset %d, not saved.\n",
               off);
    }
}

// Draw a frame.

static void I_SunCons_Blit(byte *src)
{
    hrtime_t t0;
    boolean lock;
    int field;

    if (!sc.signals_set)
    {
        // Done here and not at init so that we come after SDL's own
        // signal handlers.

        SC_InstallSignals();
    }

    // Calibrated with -vsynccal in an earlier 1280x480 mode: the
    // interrupt comes at the start of the sync pulse, so the beam
    // reaches screen line 0 after the sync and the back porch.

    // The audio thread is kept out while we race the beam: being
    // preempted for a few ms in mid-copy is what lets it catch us.

    lock = I_CG14_VsyncWait(sc.target.py, sc.lines,
                            sc.blank, sc.total, sc.copy_ns);
    t0 = gethrtime();

    field = SPARC_NextField();

    if (!SPARC_Blit(&sc.target, src, field))
    {
        // No SX: the CPU's own stores.

        SPARC_BlitCPU(&sc.target, src, field);
    }

    sc.copy_ns = gethrtime() - t0;

    if (lock)
    {
        // Hand the CPU straight to the audio thread if it has been
        // waiting for us; otherwise it may not get to run before we
        // take the lock again.

        SDL_SPARC_AudioRelease();
    }

    I_CG14_VsyncCheck(sc.target.py, sc.target.ys, sc.blank, sc.total,
                      sparcdraw.row_time, SCREENHEIGHT);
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

#endif /* #ifndef I_SUNCONS_H */
