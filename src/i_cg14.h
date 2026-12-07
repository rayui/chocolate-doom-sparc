//
// SPARC port: direct framebuffer output for the cgfourteen
// (SX / VSIMM) under Xsun.
//
// Xsun keeps the pixels of an 8-bit PseudoColor window in the blue
// channel of the cg14's 32-bit framebuffer, so if SDL has given us a
// real 8-bit window we can scale Doom's screen straight into the
// MDI_PLANAR_B32 mapping at the window's position, and skip the X
// server copy entirely.  X still owns the window, input and colormap.
//
// The direct path is only used while the window is completely
// unobscured and entirely on screen; otherwise the caller falls back
// to the normal SDL path.  sparc_direct 0 in the configuration file
// disables it.
//
// A cgsix (GX) is handled the same way: its one 8-bit plane holds the
// window's pixels as they are.  There the CPU does the drawing.
//
// The drawing itself is in i_sparc_draw.h, shared with the console.
// Included by i_sparc.h only.
//

#ifndef I_CG14_H
#define I_CG14_H

// Number of frames to draw through SDL after anything changes, so that
// borders and exposed areas get repainted by the X server.

#define CG14_SETTLE_FRAMES 2

// How often (in frames) to re-check the window position, in case a
// move was missed.

#define CG14_REQUERY_FRAMES 70

// What fb_mode says when the board is not a cgfourteen but a cgsix.

#define CG14_MODE_CG6 6

static struct
{
    boolean fb_tried;       // tried to open the framebuffer?
    int fb_fd;              // -1 once detection is over
    int fb_mode;            // 8, 16 or 32
    byte *fb;               // mapping holding our pixels, NULL if unknown
    int fb_w, fb_h;
    int detect_tries;       // > 0 while still looking for the mapping

    boolean win_tried;      // tried to attach to the current window?
    Display *dpy;           // our own connection, NULL if not attached
    Window win, wmwin;
    int x, y, w, h;         // window rectangle in screen coordinates
    boolean unobscured;
    boolean clipped;        // part of the window is cut off
    int vx0, vy0, vx1, vy1; // the part that isn't, in screen coordinates
    boolean need_pos;
    int settle;
    unsigned int frames;
    int snap_tries;         // times we have asked for a move, unanswered
} cg14;

// Open the framebuffer and note its geometry.  Which of its mappings
// holds our window's pixels is worked out later, by CG14_Detect().

static void CG14_MapFramebuffer(void)
{
    struct mdi_cfginfo cfg;
    struct fbgattr ga;
    int fd;

    cg14.fb_tried = true;

    if (!SPARC_Settings()->direct)
    {
        SPARC_NotDirect();
        return;
    }

    fd = open("/dev/fb", O_RDWR);

    if (fd < 0)
    {
        return;
    }

    if (ioctl(fd, MDI_GET_CFGINFO, &cfg) == 0)
    {
        cg14.fb_mode = cfg.mdi_mode;
        cg14.fb_w = cfg.mdi_width;
        cg14.fb_h = cfg.mdi_height;
    }
    else if (ioctl(fd, FBIOGATTR, &ga) == 0
          && ga.real_type == FBTYPE_SUNFAST_COLOR && ga.fbtype.fb_depth == 8)
    {
        // A cgsix (GX): one plain 8-bit plane.  (FBIOGTYPE would say
        // it is the older board it can stand in for.)

        cg14.fb_mode = CG14_MODE_CG6;
        cg14.fb_w = ga.fbtype.fb_width;
        cg14.fb_h = ga.fbtype.fb_height;
    }
    else
    {
        close(fd);
        return;
    }

    cg14.fb_fd = fd;
    cg14.detect_tries = 40;
}

// Find out where the X server keeps the pixels of our window.  That
// depends on how it is running: with a 24-bit default depth an 8-bit
// window lives in the blue plane of the 32-bit framebuffer; with an
// 8-bit default depth the board may be in plain 8-bit mode.  Rather
// than assume, compare what SDL has just put on the screen ("shown",
// the scaled frame, w x h) with each mapping at the window's position.
// A match also proves that our idea of the window position and pixel
// values is right.  Returns true once a decision (either way) is made.

static boolean CG14_Detect(const byte *shown, int shown_pitch, int w, int h)
{
    static const struct { int mode; off_t offset; const char *name; } maps[] =
    {
        { 32, MDI_PLANAR_B32_MAP, "blue plane" },
        { 32, MDI_PLANAR_X32_MAP, "X plane" },
        { 32, MDI_PLANAR_G32_MAP, "green plane" },
        { 32, MDI_PLANAR_R32_MAP, "red plane" },
        { 16, MDI_PLANAR_X16_MAP, "8+8 X plane" },
        { 16, MDI_PLANAR_C16_MAP, "8+8 C plane" },
        { 8,  0,                  "8-bit" },
        { CG14_MODE_CG6, CG6_VADDR_COLOR, "cgsix" },
    };
    size_t len = (size_t) cg14.fb_w * cg14.fb_h;
    boolean seen[256];
    int distinct = 0;
    int i, x, y;

    // The frame must have something in it for a match to mean anything.

    memset(seen, 0, sizeof(seen));

    for (y = 0; y < h; y += h / 16)
    {
        for (x = 0; x < w; x += 7)
        {
            int c = shown[y * shown_pitch + x];

            if (!seen[c])
            {
                seen[c] = true;
                ++distinct;
            }
        }
    }

    if (distinct < 12)
    {
        return --cg14.detect_tries <= 0;
    }

    for (i = 0; i < sizeof(maps) / sizeof(*maps); ++i)
    {
        byte *p;
        boolean match = true;

        if (maps[i].mode != cg14.fb_mode)
        {
            continue;
        }

        p = (byte *) mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED,
                          cg14.fb_fd, maps[i].offset);

        if ((void *) p == MAP_FAILED)
        {
            continue;
        }

        for (y = 0; match && y < h; y += h / 16)
        {
            // Only the part that is on the screen.

            int x0 = cg14.vx0 - cg14.x;
            int x1 = cg14.vx1 - cg14.x;

            if (cg14.y + y < cg14.vy0 || cg14.y + y >= cg14.vy1)
            {
                continue;
            }

            if (memcmp(p + (size_t) (cg14.y + y) * cg14.fb_w + cg14.x + x0,
                       shown + y * shown_pitch + x0, x1 - x0) != 0)
            {
                match = false;
            }
        }

        if (match)
        {
            cg14.fb = p;

            if (maps[i].mode == CG14_MODE_CG6 && SPARC_Settings()->sx)
            {
                // Its accelerator, for copying rows (sparc_sx 0 leaves
                // it alone, as it does SX).

                void *r = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED,
                               cg14.fb_fd, CG6_VADDR_FBC);

                if (r != MAP_FAILED)
                {
                    sparcgx.fbc = (volatile unsigned int *) r;
                    sparcgx.fb = p;
                    sparcgx.w = cg14.fb_w;
                    sparcgx.h = cg14.fb_h;
                    printf("I_SPARC: using the GX accelerator.\n");
                }
            }

            printf("I_CG14: drawing directly to the framebuffer "
                   "(%dx%d, %s, window at %d,%d).\n", cg14.fb_w, cg14.fb_h,
                   maps[i].name, cg14.x, cg14.y);
            return true;
        }

        munmap((void *) p, len);
    }

    if (--cg14.detect_tries <= 0)
    {
        printf("I_CG14: can't find the window in the framebuffer (mode %d); "
               "not drawing directly.\n", cg14.fb_mode);
        SPARC_NotDirect();
        return true;
    }

    return false;
}

static void CG14_UpdatePosition(void)
{
    XWindowAttributes wa;
    Window child;
    int x, y;

    cg14.need_pos = false;

    if (!XGetWindowAttributes(cg14.dpy, cg14.win, &wa)
     || !XTranslateCoordinates(cg14.dpy, cg14.win,
                               RootWindowOfScreen(wa.screen),
                               0, 0, &x, &y, &child))
    {
        cg14.w = 0;
        return;
    }

    // What can be seen of the window is what lies inside the screen
    // and inside every window it is nested in: a window manager may
    // make its frame smaller than a window that is too big to fit.

    {
        Window root = RootWindowOfScreen(wa.screen);
        Window w = cg14.win, parent, r, *kids;
        unsigned int nkids;
        int vx0 = x, vy0 = y, vx1 = x + wa.width, vy1 = y + wa.height;
        int ax0 = 0, ay0 = 0, ax1 = cg14.fb_w, ay1 = cg14.fb_h;

        for (;;)
        {
            if (ax0 > vx0) vx0 = ax0;
            if (ay0 > vy0) vy0 = ay0;
            if (ax1 < vx1) vx1 = ax1;
            if (ay1 < vy1) vy1 = ay1;

            if (!XQueryTree(cg14.dpy, w, &r, &parent, &kids, &nkids))
            {
                break;
            }

            if (kids != NULL)
            {
                XFree(kids);
            }

            if (parent == None || parent == root)
            {
                break;
            }

            {
                XWindowAttributes pa;
                int qx, qy;

                if (!XGetWindowAttributes(cg14.dpy, parent, &pa)
                 || !XTranslateCoordinates(cg14.dpy, parent, root, 0, 0,
                                           &qx, &qy, &child))
                {
                    break;
                }

                ax0 = qx;
                ay0 = qy;
                ax1 = qx + pa.width;
                ay1 = qy + pa.height;
            }

            w = parent;
        }

        if (x != cg14.x || y != cg14.y
         || wa.width != cg14.w || wa.height != cg14.h
         || vx0 != cg14.vx0 || vy0 != cg14.vy0
         || vx1 != cg14.vx1 || vy1 != cg14.vy1)
        {
            cg14.x = x;
            cg14.y = y;
            cg14.w = wa.width;
            cg14.h = wa.height;
            cg14.vx0 = vx0;
            cg14.vy0 = vy0;
            cg14.vx1 = vx1;
            cg14.vy1 = vy1;
            cg14.settle = CG14_SETTLE_FRAMES;
        }
    }
}

// Copying to the framebuffer is about a third faster when the left
// edge of the picture is on an 8-byte boundary (see i_sparc_sx.h), so
// ask the window manager to move the window sideways to the nearest
// one.  sparc_snap 0 leaves the window where it is put.

#define CG14_SNAP_TRIES 3

static void CG14_Snap(void)
{
    Window w = cg14.wmwin, root, parent, *kids;
    XWindowAttributes fa;
    unsigned int nkids;
    int dx = -(cg14.x & 7);

    if (dx <= -4 && cg14.x + dx + 8 + cg14.w <= cg14.fb_w)
    {
        dx += 8;
    }
    else if (cg14.x + dx < 0)
    {
        return;
    }

    // The window manager has put our window inside a frame of its own,
    // and positions are given for the frame: find it.

    for (;;)
    {
        if (!XQueryTree(cg14.dpy, w, &root, &parent, &kids, &nkids))
        {
            return;
        }

        if (kids != NULL)
        {
            XFree(kids);
        }

        if (parent == None || parent == root)
        {
            break;
        }

        w = parent;
    }

    if (!XGetWindowAttributes(cg14.dpy, w, &fa))
    {
        return;
    }

    XMoveWindow(cg14.dpy, cg14.wmwin, fa.x + dx, fa.y);
    XFlush(cg14.dpy);
}

// Forget about the current window.  Must be called before SDL destroys
// or recreates it.

static void I_CG14_Detach(void)
{
    if (cg14.dpy != NULL)
    {
        XCloseDisplay(cg14.dpy);
        cg14.dpy = NULL;
    }

    cg14.win_tried = false;
}

static void CG14_Attach(void)
{
    SDL_SysWMinfo info;
    XWindowAttributes wa;

    cg14.win_tried = true;

    SDL_VERSION(&info.version);

    if (SDL_GetWMInfo(&info) <= 0 || info.subsystem != SDL_SYSWM_X11)
    {
        return;
    }

    cg14.dpy = XOpenDisplay(NULL);

    if (cg14.dpy == NULL)
    {
        return;
    }

    cg14.win = info.info.x11.window;
    cg14.wmwin = info.info.x11.wmwindow;

    // Only an 8-bit window keeps its pixels where we expect them.

    if (!XGetWindowAttributes(cg14.dpy, cg14.win, &wa)
     || wa.depth != 8 || wa.map_state != IsViewable)
    {
        I_CG14_Detach();
        cg14.win_tried = true;
        return;
    }

    XSelectInput(cg14.dpy, cg14.win,
                 VisibilityChangeMask | StructureNotifyMask);
    XSelectInput(cg14.dpy, cg14.wmwin, StructureNotifyMask);

    // We can't ask for the current visibility state, only hear about
    // changes.  The window has only just been created and raised, so
    // assume it is on top until told otherwise.

    cg14.unobscured = true;
    cg14.x = cg14.y = cg14.w = cg14.h = -1;
    cg14.settle = CG14_SETTLE_FRAMES;
    cg14.frames = 0;
    cg14.snap_tries = SPARC_Settings()->snap ? 0 : CG14_SNAP_TRIES;

    CG14_UpdatePosition();

}

// Called once per frame.  If the direct path can be used for this
// frame, returns a pointer to the framebuffer byte at the top left
// corner of the window and sets *pitch; otherwise returns NULL.
// w and h are the size the window is expected to be.

static byte *I_CG14_Begin(int w, int h, int *pitch, const byte *shown,
                          int shown_pitch)
{
    XEvent ev;

    if (!cg14.fb_tried)
    {
        CG14_MapFramebuffer();
    }

    if (cg14.fb == NULL && cg14.detect_tries <= 0)
    {
        return NULL;
    }

    if (!cg14.win_tried)
    {
        CG14_Attach();
    }

    if (cg14.dpy == NULL)
    {
        return NULL;
    }

    while (XPending(cg14.dpy) > 0)
    {
        XNextEvent(cg14.dpy, &ev);

        switch (ev.type)
        {
            case VisibilityNotify:
                if (ev.xvisibility.window == cg14.win)
                {
                    cg14.unobscured =
                        ev.xvisibility.state == VisibilityUnobscured;
                    cg14.settle = CG14_SETTLE_FRAMES;
                }
                break;

            case UnmapNotify:
                cg14.unobscured = false;
                cg14.settle = CG14_SETTLE_FRAMES;
                break;

            case ConfigureNotify:
            case ReparentNotify:
            case MapNotify:
            case GravityNotify:
                cg14.need_pos = true;
                cg14.settle = CG14_SETTLE_FRAMES;
                break;

            default:
                break;
        }
    }

    ++cg14.frames;

    if (cg14.need_pos || (cg14.frames % CG14_REQUERY_FRAMES) == 0)
    {
        CG14_UpdatePosition();
    }

    if (cg14.settle > 0)
    {
        --cg14.settle;
        return NULL;
    }

    if (!cg14.unobscured
     || cg14.w != w || cg14.h != h
     || cg14.vx0 >= cg14.vx1 || cg14.vy0 >= cg14.vy1)
    {
        return NULL;
    }

    // A window that is partly cut off by the screen edge or by its
    // frame (a 1280-wide one always is, once the window manager has put
    // a border round it) can still be drawn directly, but only by code
    // that clips.

    cg14.clipped = cg14.vx0 != cg14.x || cg14.vy0 != cg14.y
                || cg14.vx1 != cg14.x + cg14.w
                || cg14.vy1 != cg14.y + cg14.h;

    // The window has stopped moving.  If the window manager doesn't do
    // as asked after a few tries, leave it be.

    if ((cg14.x & 7) == 0)
    {
        if (cg14.snap_tries < CG14_SNAP_TRIES)
        {
            cg14.snap_tries = 0;
        }
    }
    else if (!cg14.clipped && cg14.snap_tries < CG14_SNAP_TRIES)
    {
        ++cg14.snap_tries;
        cg14.settle = CG14_SETTLE_FRAMES;
        CG14_Snap();
        return NULL;
    }

    if (cg14.fb == NULL)
    {
        // The last frame went through SDL and is on the screen now:
        // use it to find the right mapping.  Until that is settled,
        // keep drawing through SDL.

        if (CG14_Detect(shown, shown_pitch, w, h))
        {
            cg14.detect_tries = 0;
            close(cg14.fb_fd);
            cg14.fb_fd = -1;
        }

        if (cg14.fb == NULL)
        {
            return NULL;
        }
    }

    *pitch = cg14.fb_w;

    return cg14.fb + (long) cg14.y * cg14.fb_w + cg14.x;
}

// The X and green planes, for the hardware effects.  Only looked for
// when an effect is wanted and the board is in 32-bit mode.

static struct
{
    boolean tried;
    int fd;
    byte *xpl, *gpl;
} cg14fx = { false, -1, NULL, NULL };

static void CG14_MapPlanes(void)
{
    size_t len = (size_t) cg14.fb_w * cg14.fb_h;
    void *x, *g;
    int fd;

    cg14fx.tried = true;

    if (sparcopt.fx == SPARC_FX_NONE || cg14.fb_mode != 32)
    {
        return;
    }

    fd = open("/dev/fb", O_RDWR);

    if (fd < 0)
    {
        return;
    }

    x = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
             MDI_PLANAR_X32_MAP);
    g = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
             MDI_PLANAR_G32_MAP);

    if (x == MAP_FAILED || g == MAP_FAILED)
    {
        close(fd);
        return;
    }

    cg14fx.fd = fd;
    cg14fx.xpl = (byte *) x;
    cg14fx.gpl = (byte *) g;
}

// Draw a frame straight into the framebuffer if that is possible right
// now.  screen is SDL's 8-bit window surface, mode the scaling in use.
// Returns false if the frame still has to go through SDL.

static boolean I_CG14_Frame(byte *src, SDL_Surface *screen,
                            screen_mode_t *mode)
{
    extern int i_scale_field;
    static hrtime_t copy_ns;
    sparc_target_t t;
    hrtime_t t0;
    byte *dest;
    boolean lock, whole, drawn = true;
    int pitch, field;
    int x_offset = (screen->w - mode->width) / 2;
    int y_offset = (screen->h - mode->height) / 2;

    SPARC_Options();

    dest = I_CG14_Begin(screen->w, screen->h, &pitch,
                        (const byte *) screen->pixels, screen->pitch);

    if (dest == NULL)
    {
        // SDL draws this one: take the effects away, and remember that
        // the screen won't hold what we last put there.

        SPARC_FxUnmark();
        SPARC_Invalidate();
        return false;
    }

    if (!cg14fx.tried)
    {
        CG14_MapPlanes();
    }

    t.fd = cg14fx.fd;
    t.pic = cg14.fb;
    t.xpl = cg14fx.xpl;
    t.gpl = cg14fx.gpl;
    t.pitch = cg14.fb_w;
    t.lines = cg14.fb_h;
    t.px = cg14.x + x_offset;
    t.py = cg14.y + y_offset;
    // Whole multiples of 320x200, or with aspect_ratio_correct of
    // 320x240.

    t.xs = mode->width / SCREENWIDTH;
    t.ys = t.xs;
    t.tall = mode->height == SCREENHEIGHT * t.xs * 6 / 5;
    t.vx0 = cg14.vx0;
    t.vy0 = cg14.vy0;
    t.vx1 = cg14.vx1;
    t.vy1 = cg14.vy1;
    t.own_tables = false;

    field = SPARC_NextField();

    // Assumes the normal 1280x1024x76 mode: 1066 lines in all, and (by
    // analogy with the calibrated console mode) the retrace interrupt
    // at the start of the sync pulse: 8 lines of sync + 32 of back
    // porch before screen line 0.

    lock = I_CG14_VsyncWait(t.py, mode->height, 39, cg14.fb_h + 42,
                            copy_ns);
    t0 = gethrtime();

    whole = mode->width % SCREENWIDTH == 0
         && (t.tall || mode->height == SCREENHEIGHT * t.xs);

    if (!whole || !SPARC_Blit(&t, src, field))
    {
        SPARC_FxUnmark();

        if (cg14.clipped)
        {
            // Only SPARC_Blit() knows how to clip.

            SPARC_Invalidate();
            drawn = false;
        }
        else if (!whole || !SPARC_BlitCPU(&t, src, field))
        {
            // Unenlarged (where the CPU's own copy is the faster) or
            // an odd size: the ordinary scalers, pointed at the
            // framebuffer.

            SPARC_Invalidate();
            I_InitScale(src, dest + y_offset * pitch + x_offset, pitch);
            i_scale_field = field;
            if (!SPARC_DrawTall(mode, src, dest + y_offset * pitch + x_offset,
                               pitch))
            {
                mode->DrawScreen(0, 0, SCREENWIDTH, SCREENHEIGHT);
            }
            i_scale_field = -1;
        }
    }

    copy_ns = gethrtime() - t0;

    if (lock)
    {
        SDL_SPARC_AudioRelease();
    }

    return drawn;
}

#endif /* #ifndef I_CG14_H */
