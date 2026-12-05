//
// SPARCstation 20 port: direct framebuffer output for the cgfourteen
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
// to the normal SDL path.  Set DOOM_NODIRECT to disable it.
//
// This file is included by i_video.c only.
//

#ifndef I_CG14_H
#define I_CG14_H

#if defined(__sun) && defined(__sparc)

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/ioccom.h>
#include <sys/cg14io.h>
#include <sys/cg14reg.h>
#include <sys/fbio.h>
#include <sys/time.h>
#include <pthread.h>
#include <sched.h>
#include <sys/sxio.h>
#include <sys/sxreg.h>
#include <string.h>
#include <stdint.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include "SDL_syswm.h"

#define I_CG14_SUPPORTED

// Number of frames to draw through SDL after anything changes, so that
// borders and exposed areas get repainted by the X server.

#define CG14_SETTLE_FRAMES 2

// How often (in frames) to re-check the window position, in case a
// move was missed.

#define CG14_REQUERY_FRAMES 70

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
} cg14;

// Open the framebuffer and note its geometry.  Which of its mappings
// holds our window's pixels is worked out later, by CG14_Detect().

static void CG14_MapFramebuffer(void)
{
    struct mdi_cfginfo cfg;
    int fd;

    cg14.fb_tried = true;

    if (getenv("DOOM_NODIRECT") != NULL)
    {
        return;
    }

    fd = open("/dev/fb", O_RDWR);

    if (fd < 0)
    {
        return;
    }

    if (ioctl(fd, MDI_GET_CFGINFO, &cfg) < 0)
    {
        close(fd);
        return;
    }

    cg14.fb_fd = fd;
    cg14.fb_mode = cfg.mdi_mode;
    cg14.fb_w = cfg.mdi_width;
    cg14.fb_h = cfg.mdi_height;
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

                if (getenv("DOOM_CG14DEBUG") != NULL)
                {
                    const byte *a = p + (size_t) (cg14.y + y) * cg14.fb_w
                                  + cg14.x;
                    const byte *b = shown + y * shown_pitch;
                    int first = -1, last = -1, bad = 0, q;

                    for (q = x0; q < x1; ++q)
                    {
                        if (a[q] != b[q])
                        {
                            if (first < 0) first = q;
                            last = q;
                            ++bad;
                        }
                    }

                    fprintf(stderr, "I_CG14: %s: win %d,%d %dx%d row %d "
                            "cols %d-%d: %d differ (%d..%d) fb %02x "
                            "shown %02x\n", maps[i].name, cg14.x, cg14.y,
                            w, h, y, x0, x1, bad, first, last,
                            a[first], b[first]);
                }
            }
        }

        if (match)
        {
            cg14.fb = p;
            printf("I_CG14: drawing directly to the cgfourteen framebuffer "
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

    CG14_UpdatePosition();

}

//
// -vsync / DOOM_VSYNC: tear avoidance.
//
// Simply waiting for the vertical retrace before every frame costs a
// quarter of the frame rate, so instead we keep track of where the
// monitor's beam is and only hold a frame back for the short time in
// which the copy and the beam would cross.
//
// A helper thread sleeps in FBIOVERTICAL and timestamps each retrace;
// from that we know the phase and period of the refresh.  The copy
// runs top to bottom in copy_ns; the beam takes lines * line_time to
// cross the same rows.  If the copy is the faster of the two it must
// not start just after the beam has entered the picture (it would
// overtake it); if it is the slower it must not start just before the
// beam enters (the beam would overtake it).
//
// DOOM_VSYNC_OFFSET (in scan lines, may be negative) shifts where we
// think the beam is, in case the retrace interrupt isn't where assumed.
//

static struct
{
    int state;              // 0 = not tried, 1 = running, -1 = off
    int fd;
    pthread_t thread;
    pthread_mutex_t lock;
    volatile int stop;
    int samples;
    hrtime_t first;         // first retrace seen
    hrtime_t phase;         // time of a retrace
    hrtime_t period;        // refresh period, ns
    int offset_lines;
    hrtime_t slack;         // allowance for the copy being held up
    boolean count_only;     // DOOM_TEARCOUNT: watch, but never wait
    int frames, torn;
} vs;

static void *CG14_VsyncThread(void *arg)
{
    hrtime_t t, pred, err, last = 0;
    int dummy = 0;

    while (!vs.stop)
    {
        if (ioctl(vs.fd, FBIOVERTICAL, &dummy) < 0)
        {
            break;
        }

        t = gethrtime();

        pthread_mutex_lock(&vs.lock);

        if (vs.samples == 0)
        {
            vs.first = vs.phase = t;
        }
        else if (vs.samples < 32)
        {
            // Rough period: the median of the first 31 intervals.

            static hrtime_t d[31];
            int n = vs.samples - 1, i;
            hrtime_t v = t - last;

            for (i = n; i > 0 && d[i - 1] > v; --i)
            {
                d[i] = d[i - 1];
            }

            d[i] = v;
            vs.period = d[(n + 1) / 2];
            vs.first = vs.phase = t;
        }
        else
        {
            hrtime_t k = (t - vs.phase + vs.period / 2) / vs.period;

            pred = vs.phase + k * vs.period;
            err = t - pred;

            // Wakeups can only be late, so an early sample is the
            // truer one; otherwise creep towards it to follow drift.

            if (err < 0)
            {
                vs.phase = t;
            }
            else
            {
                vs.phase = pred + err / 16;
            }

            // Refine the period over the whole run.

            k = (t - vs.first + vs.period / 2) / vs.period;

            if (k >= 64 && err > -200000 && err < 200000)
            {
                vs.period = (t - vs.first) / k;
            }
        }

        last = t;
        ++vs.samples;

        pthread_mutex_unlock(&vs.lock);
    }

    return NULL;
}

static void I_CG14_VsyncStart(void)
{
    char *env;

    vs.state = -1;

    vs.count_only = false;

    if (getenv("DOOM_VSYNC") == NULL && M_CheckParm("-vsync") <= 0
     && M_CheckParm("-vsynccal") <= 0)
    {
        if (getenv("DOOM_TEARCOUNT") == NULL)
        {
            return;
        }

        vs.count_only = true;
    }

    env = getenv("DOOM_VSYNC_SLACK");
    vs.slack = (env != NULL ? atoi(env) : 300) * 1000LL;
    vs.frames = vs.torn = 0;

    vs.fd = open("/dev/fb", O_RDWR);

    if (vs.fd < 0)
    {
        return;
    }

    env = getenv("DOOM_VSYNC_OFFSET");
    vs.offset_lines = env != NULL ? atoi(env) : 0;
    vs.stop = 0;
    vs.samples = 0;
    vs.period = 0;
    pthread_mutex_init(&vs.lock, NULL);

    if (pthread_create(&vs.thread, NULL, CG14_VsyncThread, NULL) != 0)
    {
        close(vs.fd);
        return;
    }

    vs.state = 1;
}

// Must be called before the video mode is changed.

static void I_CG14_VsyncStop(void)
{
    if (vs.state == 1)
    {
        vs.stop = 1;
        pthread_join(vs.thread, NULL);
        close(vs.fd);
        printf("I_CG14: refresh period measured as %lld ns over %d "
               "retraces.\n", (long long) vs.period, vs.samples);
        printf("I_CG14: %d of %d frames torn.\n", vs.torn, vs.frames);
    }

    vs.state = 0;
}

// Work out afterwards whether a frame was torn.  row_time[i] is when
// picture row i was written (0 if it was left alone); row i starts at
// screen line top + i * lines_per_row.  A frame is torn if the beam
// passed some of its rows before they were written and others after.

static void I_CG14_VsyncCheck(int top, int lines_per_row, int blank_lines,
                              int total_lines, hrtime_t *row_time,
                              int nrows)
{
    hrtime_t phase, period, line, n, first = 0;
    boolean have = false, torn = false;
    int i;

    if (vs.state != 1)
    {
        return;
    }

    pthread_mutex_lock(&vs.lock);
    phase = vs.phase;
    period = vs.period;
    i = vs.samples;
    pthread_mutex_unlock(&vs.lock);

    if (i < 40 || period <= 0)
    {
        return;
    }

    line = period / total_lines;

    for (i = 0; i < nrows; ++i)
    {
        hrtime_t d;

        if (row_time[i] == 0)
        {
            continue;
        }

        d = row_time[i] - phase
          - (blank_lines + top + i * lines_per_row + vs.offset_lines) * line;
        n = d >= 0 ? d / period : -((-d + period - 1) / period);

        if (!have)
        {
            first = n;
            have = true;
        }
        else if (n != first)
        {
            torn = true;
        }
    }

    if (have)
    {
        ++vs.frames;
        vs.torn += torn;
    }
}

// How long to hold a frame back so that copying it doesn't tear, or 0
// if it can go now.  top and lines say which screen lines are about to
// be written, blank_lines is the number of lines between the retrace
// interrupt and screen line 0, total_lines the number of lines in a
// whole refresh, and copy_ns how long the copy takes.

static hrtime_t I_CG14_VsyncDelay(int top, int lines, int blank_lines,
                                  int total_lines, hrtime_t copy_ns)
{
    hrtime_t phase, period, line, now, since, beam, d;
    hrtime_t margin;

    if (vs.state == 0)
    {
        I_CG14_VsyncStart();
    }

    if (vs.state != 1 || vs.count_only)
    {
        return 0;
    }

    margin = vs.slack;

    pthread_mutex_lock(&vs.lock);
    phase = vs.phase;
    period = vs.period;
    now = vs.samples;
    pthread_mutex_unlock(&vs.lock);

    if (now < 40 || period <= 0)
    {
        return 0;
    }

    line = period / total_lines;
    beam = lines * line;
    now = gethrtime();

    // Time since the beam last arrived at the top of the picture.

    since = (now - phase - (blank_lines + top + vs.offset_lines) * line)
          % period;

    if (since < 0)
    {
        since += period;
    }

    if (copy_ns < beam)
    {
        // Copy is faster: unsafe for d after the beam enters.

        d = beam - copy_ns * 3 / 4 + margin;

        if (d >= period - margin)
        {
            return 0;
        }

        if (since < d)
        {
            return d - since;
        }
        else if (since > period - margin)
        {
            return (period - since) + d;
        }
    }
    else
    {
        // Copy is slower: unsafe for d before the beam enters.

        d = copy_ns * 5 / 4 - beam + margin;

        if (d >= period - margin)
        {
            return 0;
        }

        if (period - since < d)
        {
            return (period - since) + margin;
        }
    }

    return 0;
}

// Wait until the copy can start.  The audio thread is the one thing
// that regularly takes the CPU away for milliseconds at a time, and if
// it does that in mid-copy the beam catches up.  So it is let run
// while we wait, and then held off (SDL_LockAudio) just for the copy
// itself, using a hand-off added to our SDL (see SDL_audio.c): plain
// SDL_LockAudio() starved the audio thread.  Returns true if audio is
// held and must be let go with SDL_SS20_AudioRelease() after the copy.

extern void SDL_SS20_AudioHold(void);
extern void SDL_SS20_AudioRelease(void);

static boolean I_CG14_VsyncWait(int top, int lines, int blank_lines,
                                int total_lines, hrtime_t copy_ns)
{
    static int lock_audio = -1;
    hrtime_t d, target;
    int tries;

    if (lock_audio < 0)
    {
        lock_audio = getenv("DOOM_VSYNC_NOLOCK") == NULL;
    }

    for (tries = 0; ; ++tries)
    {
        d = I_CG14_VsyncDelay(top, lines, blank_lines, total_lines,
                              copy_ns);

        if (vs.state != 1 || vs.count_only)
        {
            return false;
        }

        if (d > 0)
        {
            target = gethrtime() + d;

            while (gethrtime() < target)
            {
                sched_yield();
            }
        }

        if (!lock_audio)
        {
            return false;
        }

        // Taking the lock can itself take a while if the audio thread
        // is busy mixing, so check that it is still a good moment.

        {
            long long a0 = gethrtime(), a1;

            SDL_SS20_AudioHold();
            a1 = gethrtime() - a0;
            prof_lk_acq_sum += a1;
            if (a1 > prof_lk_acq_max) prof_lk_acq_max = a1;
        }

        if (tries >= 3
         || I_CG14_VsyncDelay(top, lines, blank_lines, total_lines,
                              copy_ns) == 0)
        {
            return true;
        }

        SDL_SS20_AudioRelease();
    }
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

//
// SX (SPAM) pixel accelerator.  The SS20's SX can move data between
// main memory and the VSIMM about three times faster than the CPU can
// store to it.  Instructions are issued by writing an instruction word
// to the "SX view" of the memory it refers to (an mmap of /dev/sx0 at
// the original virtual address), or to the instruction queue register
// for register-only operations.  SX reads DRAM behind the CPU cache's
// back, so the picture is first copied into a staging buffer that has
// been marked uncached.  Set DOOM_NOSX to disable.
//

#define CG14_SX_MEM(op, type, reg, cnt, off) \
    (0x80000000U | ((cnt) << 23) | ((op) << 19) | ((type) << 14) \
     | ((reg) << 7) | (off))
#define CG14_SX_LDB(reg, cnt, off) CG14_SX_MEM(0xa, 0x00, reg, cnt, off)
#define CG14_SX_STB(reg, cnt, off) CG14_SX_MEM(0x0, 0x00, reg, cnt, off)
#define CG14_SX_STW(reg, cnt, off) CG14_SX_MEM(0x0, 0x18, reg, cnt, off)
#define CG14_SX_SLLI(sa, imm, d, cnt) \
    (0xc0000000U | ((cnt) << 24) | (5 << 21) | ((sa) << 14) | ((d) << 7) \
     | (imm))
#define CG14_SX_ORV(sa, sb, d, cnt) \
    (0xb0000000U | ((cnt) << 24) | (6 << 21) | ((sa) << 14) | ((d) << 7) \
     | (sb))

#define CG14_SX_BUSY 0x8000

static struct
{
    boolean tried;
    volatile struct sx_register_address *regs;   // NULL if unavailable
    byte *fb;               // SX view of cg14.fb
    byte *stage;            // uncached copy of the game screen
    byte *sxstage;          // SX view of stage
    int fd;
    byte *gfb;              // SX view of the green plane (-smooth)
} cg14sx;

static inline void CG14_SXMem(byte *addr, unsigned int insn)
{
    *(volatile unsigned int *) ((unsigned long) addr & ~7UL)
        = insn | ((unsigned long) addr & 7);
}

// Bytes per staged row: room for a row enlarged four times, plus slack
// for alignment, rounded up so that no row straddles two pages.  SX
// resolves one page per instruction, and the staging buffer's pages
// aren't next to each other in physical memory.

#define CG14_SX_STAGEROW 2048
#define CG14_SX_ST(reg, cnt, off)  CG14_SX_MEM(0x0, 0x1b, reg, cnt, off)
#define CG14_SX_SCATTER(sa, sp, d, cnt) \
    (0xe0000000U | ((cnt) << 24) | (2 << 21) | ((sa) << 14) | ((d) << 7) \
     | (sp))
#define CG14_SX_LD(reg, cnt, off)  CG14_SX_MEM(0xa, 0x1b, reg, cnt, off)

// Enlarge one row of pixels sideways, on the CPU, into out (which must
// be 4-byte aligned).  If sh is not zero the row is written starting
// sh bits (8, 16 or 24) into out, for a picture that doesn't start on
// a 4-byte boundary on screen; the bits before it are left zero.

static inline __attribute__((always_inline)) void
CG14_ExpandBody(const byte *src, unsigned int *out, int scale,
                const int sh, const boolean shifted)
{
    unsigned int prev = 0;
    int x;

#define CG14_EMIT(w) \
    do { \
        unsigned int w_ = (w); \
        if (!shifted) *out++ = w_; \
        else { *out++ = (prev << (32 - sh)) | (w_ >> sh); prev = w_; } \
    } while (0)

    if (scale == 3 && ((unsigned long) src & 3) == 0)
    {
        const unsigned int *w = (const unsigned int *) src;

        for (x = 0; x < SCREENWIDTH / 4; ++x)
        {
            unsigned int v = *w++;
            unsigned int a = v >> 24, b = (v >> 16) & 0xff;
            unsigned int c = (v >> 8) & 0xff, d = v & 0xff;

            CG14_EMIT((a * 0x01010100) | b);
            CG14_EMIT((b * 0x01010000) | (c * 0x0101));
            CG14_EMIT((c << 24) | (d * 0x010101));
        }
    }
    else if (scale == 2 && ((unsigned long) src & 3) == 0)
    {
        const unsigned int *w = (const unsigned int *) src;

        for (x = 0; x < SCREENWIDTH / 4; ++x)
        {
            unsigned int v = *w++;
            unsigned int hi = v >> 16, lo = v & 0xffff;

            // abcd -> aabb ccdd

            CG14_EMIT(((hi & 0xff00) << 16) | ((hi & 0xff00) << 8)
                      | ((hi & 0xff) << 8) | (hi & 0xff));
            CG14_EMIT(((lo & 0xff00) << 16) | ((lo & 0xff00) << 8)
                      | ((lo & 0xff) << 8) | (lo & 0xff));
        }
    }
    else if (scale == 4 && ((unsigned long) src & 3) == 0)
    {
        const unsigned int *w = (const unsigned int *) src;

        for (x = 0; x < SCREENWIDTH / 4; ++x)
        {
            unsigned int v = *w++;
            unsigned int t;

            t = v >> 24;          t |= t << 8; CG14_EMIT(t | (t << 16));
            t = (v >> 16) & 0xff; t |= t << 8; CG14_EMIT(t | (t << 16));
            t = (v >> 8) & 0xff;  t |= t << 8; CG14_EMIT(t | (t << 16));
            t = v & 0xff;         t |= t << 8; CG14_EMIT(t | (t << 16));
        }
    }
    else
    {
        static unsigned int tmp[SCREENWIDTH * 4 / 4 + 1];
        byte *o = (byte *) tmp;
        int k;

        for (x = 0; x < SCREENWIDTH; ++x)
        {
            for (k = 0; k < scale; ++k)
            {
                *o++ = src[x];
            }
        }

        for (x = 0; x < (SCREENWIDTH * scale + 3) / 4; ++x)
        {
            CG14_EMIT(tmp[x]);
        }
    }

    if (shifted)
    {
        *out = prev << (32 - sh);
    }

#undef CG14_EMIT
}

static void CG14_ExpandRow(const byte *src, unsigned int *out, int scale,
                           int sh)
{
    if (sh == 0)
    {
        CG14_ExpandBody(src, out, scale, 0, false);
    }
    else
    {
        CG14_ExpandBody(src, out, scale, sh, true);
    }
}

// Draw the picture by enlarging each row sideways on the CPU into the
// staging buffer, then having SX copy that row to each of the screen
// rows it covers, 32 longs at a time.  Works for any alignment: the odd
// bytes before the first whole long on screen, and after the last, go
// as bytes.

static void CG14_SXStageBlit(byte *src, int px, int py, int scale,
                             int field)
{
    int pitch = cg14.fb_w;
    int cx0 = px < cg14.vx0 ? cg14.vx0 - px : 0;
    int cx1 = px + SCREENWIDTH * scale > cg14.vx1
            ? cg14.vx1 - px : SCREENWIDTH * scale;
    byte *d = cg14sx.fb + (long) py * pitch + px + cx0;
    static unsigned int ebuf[CG14_SX_STAGEROW / 4 + 2]
        __attribute__((aligned(8)));
    static unsigned int tbuf[CG14_SX_STAGEROW / 4 + 2]
        __attribute__((aligned(8)));
    int n = cx1 - cx0;
    int m = (int) ((unsigned long) d & 3);
    int head = (4 - m) & 3;
    int longs = (n - head) / 4;
    // Where the row starts within its staging slot: placed so that the
    // longs begin on an 8-byte boundary there (loads that don't are
    // much slower: measured 10-12.5ms a frame at 2x against 7.7).
    int so = (8 - head) & 7;
    int nwords = (so + n + 7) / 8;
    int row = 0;
    int y, k, c;
    static struct { byte *at; byte b[8]; } edge[SCREENHEIGHT * 4];
    int nedge = 0;

    // Nothing worth drawing in a sliver.

    if (n < 8)
    {
        return;
    }

    for (y = 0; y < SCREENHEIGHT; ++y)
    {
        byte *srow = cg14sx.stage + y * CG14_SX_STAGEROW;
        byte *sx_s = cg14sx.sxstage + y * CG14_SX_STAGEROW + so;
        uint64_t *o = (uint64_t *) srow;
        uint64_t *g;

        // Skip source rows that are entirely off the screen.

        if (py + row + scale <= cg14.vy0 || py + row >= cg14.vy1)
        {
            src += SCREENWIDTH;
            d += scale * pitch;
            row += scale;
            continue;
        }

        if (cx0 == 0)
        {
            // so is 0, or 5 to 7 when the picture starts 3 to 1 bytes
            // before a 4-byte boundary on screen.

            if (so != 0)
            {
                ebuf[0] = 0;
            }

            CG14_ExpandRow(src, ebuf + so / 4, scale, (so & 3) * 8);
        }
        else
        {
            CG14_ExpandRow(src, tbuf, scale, 0);
            memcpy((byte *) ebuf + so, (byte *) tbuf + cx0, n);
        }

        g = (uint64_t *) ebuf;

        for (k = 0; k < nwords; ++k)
        {
            *o++ = *g++;
        }

        for (c = 0; c < longs; c += 32)
        {
            int cnt = longs - c > 32 ? 32 : longs - c;

            CG14_SXMem(sx_s + head + c * 4, CG14_SX_LD(8, cnt - 1, 0));

            for (k = 0; k < scale; ++k)
            {
                if ((field < 0 || ((row + k) & 1) == field)
                 && py + row + k >= cg14.vy0 && py + row + k < cg14.vy1)
                {
                    CG14_SXMem(d + head + c * 4 + k * pitch,
                               CG14_SX_ST(8, cnt - 1, 0));
                }
            }
        }

        for (k = 0; k < scale; ++k)
        {
            if ((field >= 0 && ((row + k) & 1) != field)
             || py + row + k < cg14.vy0 || py + row + k >= cg14.vy1)
            {
                continue;
            }

            // The few odd bytes at each end are written by the CPU,
            // but not yet: touching the screen while SX is busy makes
            // the CPU wait for it (2ms a frame).  Note them for later.

            if (nedge < (int) (sizeof(edge) / sizeof(*edge)))
            {
                const byte *cs = (const byte *) ebuf + so;
                int q, j = 0;

                edge[nedge].at = cg14.fb + (d - cg14sx.fb) + k * pitch;

                for (q = 0; q < head; ++q)
                {
                    edge[nedge].b[j++] = cs[q];
                }

                for (q = head + longs * 4; q < n; ++q)
                {
                    edge[nedge].b[j++] = cs[q];
                }

                ++nedge;
            }
        }

        src += SCREENWIDTH;
        d += scale * pitch;
        row += scale;
    }

    while (cg14sx.regs->s_csr & CG14_SX_BUSY)
    {
    }

    if (head > 0 || head + longs * 4 < n)
    {
        for (k = 0; k < nedge; ++k)
        {
            byte *cd = edge[k].at;
            int q, j = 0;

            for (q = 0; q < head; ++q)
            {
                cd[q] = edge[k].b[j++];
            }

            for (q = head + longs * 4; q < n; ++q)
            {
                cd[q] = edge[k].b[j++];
            }
        }
    }
}

// -noise: film grain, added by the display hardware itself.
//
// With the board in 32-bit mode an 8-bit window uses only the blue
// byte of each pixel (as an index into colour table 1); the green byte
// is spare.  The cgfourteen can blend two sources per pixel on the way
// to the screen, and the X byte of each pixel picks which, through the
// X look-up table.  So: the green bytes under the picture are filled
// once with random numbers, colour table 2 is loaded with greys that
// have a small alpha, and the picture's X bytes point at an X look-up
// entry that says "blue byte through table 1, blended with green byte
// through table 2".  Every screen pixel then gets its own true-colour
// nudge, and it costs nothing per frame.  (DOOM_NOISE_MOVE reloads
// table 2 with the greys in a different order each frame, which makes
// the grain move but costs a wait for vertical retrace every frame.)
//
// -noise <n> or DOOM_NOISE=<n> sets the strength (alpha, 1-255;
// default 8).  Everything changed is put back on exit.

#define CG14_NOISE_XLUT_INDEX 1
#define CG14_NOISE_XLUT_VALUE 0x66  // left: B via CLUT1; right: G via CLUT2

static struct
{
    int enabled;            // -1 = not looked at yet
    int alpha;
    int fd;
    byte *xp, *gp;          // X and green planes
    boolean tables;         // look-up tables changed
    boolean rect;           // a rectangle is set up
    int rx, ry, rw, rh;
    byte oldx;              // X value the rectangle had before
    unsigned char old_xlut[3];
    unsigned char old_a1[256];      // table 1's alphas
    boolean grain;                  // -noise given
    unsigned char old_a[256], old_r[256], old_g[256], old_b[256];
    unsigned char grey[256];
    unsigned int seed;
    boolean smooth;                 // -smooth rather than -noise
    boolean moving;                 // grain changes every frame
} cg14noise = { -1 };

static void CG14_NoiseTable(int offset)
{
    unsigned char a[256], v[256];
    struct mdi_set_clut cl;
    int i;

    for (i = 0; i < 256; ++i)
    {
        // Alpha is the weight of the *picture* (the left source), so
        // a faint grain is an alpha near 255.
        a[i] = (unsigned char) (255 - cg14noise.alpha);
        v[i] = cg14noise.grey[(i + offset) & 255];
    }

    cl.lut = MDI_CLUT2;
    cl.index = 0;
    cl.count = 256;
    cl.alpha = a;
    cl.red = v;
    cl.green = v;
    cl.blue = v;
    ioctl(cg14noise.fd, MDI_SET_CLUT, &cl);
}

// Give the rectangle back its old X bytes.

static void CG14_NoiseRectOff(void)
{
    int y;

    if (!cg14noise.rect)
    {
        return;
    }

    for (y = 0; y < cg14noise.rh; ++y)
    {
        memset(cg14noise.xp + (size_t) (cg14noise.ry + y) * cg14.fb_w
                + cg14noise.rx, cg14noise.oldx, cg14noise.rw);
    }

    cg14noise.rect = false;
}

static void CG14_NoiseShutdown(void)
{
    struct mdi_set_xlut xl;
    struct mdi_set_clut cl;

    CG14_NoiseRectOff();

    if (!cg14noise.tables)
    {
        return;
    }

    memset(&xl, 0, sizeof(xl));
    xl.mask = 0xff;
    xl.index = CG14_NOISE_XLUT_INDEX;
    xl.count = 3;
    xl.xbuf = cg14noise.old_xlut;
    ioctl(cg14noise.fd, MDI_SET_XLUT, &xl);

    if (cg14noise.smooth && cg14noise.grain)
    {
        // Table 1 belongs to the X server; only its alphas were ours.

        unsigned char r[256], g[256], b[256], a[256];

        cl.lut = MDI_CLUT1;
        cl.index = 0;
        cl.count = 256;
        cl.alpha = a;
        cl.red = r;
        cl.green = g;
        cl.blue = b;

        if (ioctl(cg14noise.fd, MDI_GET_CLUT, &cl) == 0)
        {
            cl.alpha = cg14noise.old_a1;
            ioctl(cg14noise.fd, MDI_SET_CLUT, &cl);
        }
    }

    cl.lut = MDI_CLUT2;
    cl.index = 0;
    cl.count = 256;
    cl.alpha = cg14noise.old_a;
    cl.red = cg14noise.old_r;
    cl.green = cg14noise.old_g;
    cl.blue = cg14noise.old_b;
    ioctl(cg14noise.fd, MDI_SET_CLUT, &cl);

    cg14noise.tables = false;
}

// New random numbers for one row of the rectangle: in the green plane
// for plain grain, in the X plane for grain with smoothing.

static void CG14_NoiseRow(int y)
{
    size_t o = (size_t) (cg14noise.ry + y) * cg14.fb_w + cg14noise.rx;
    unsigned int *p = (unsigned int *) (((unsigned long)
                       ((cg14noise.smooth ? cg14noise.xp : cg14noise.gp) + o)
                       + 3) & ~3UL);
    int n = (cg14noise.rw - 4) / 4;
    int i;

    // Whole longs only; the odd bytes at the ends keep what they had.

    if (cg14noise.smooth)
    {
        static const unsigned int pick[4] =
        {
            CG14_NOISE_XLUT_INDEX, CG14_NOISE_XLUT_INDEX + 1,
            CG14_NOISE_XLUT_INDEX + 2, CG14_NOISE_XLUT_INDEX
        };

        for (i = 0; i < n; ++i)
        {
            unsigned int s;

            cg14noise.seed = cg14noise.seed * 1103515245 + 12345;
            s = cg14noise.seed >> 12;
            p[i] = (pick[s & 3] << 24) | (pick[(s >> 2) & 3] << 16)
                 | (pick[(s >> 4) & 3] << 8) | pick[(s >> 6) & 3];
        }
    }
    else
    {
        for (i = 0; i < n; ++i)
        {
            cg14noise.seed = cg14noise.seed * 1103515245 + 12345;
            p[i] = cg14noise.seed ^ (cg14noise.seed >> 13);
        }
    }
}

// Called every frame that is drawn directly, with the picture's place
// on screen.  Returns false if the grain can't be had.

static boolean CG14_NoiseFrame(int px, int py, int w, int h)
{
    size_t len = (size_t) cg14.fb_w * cg14.fb_h;
    int i, y;

    if (cg14noise.enabled < 0)
    {
        int parm = M_CheckParmWithArgs("-noise", 1);
        const char *env = getenv("DOOM_NOISE");

        cg14noise.enabled = parm > 0 || M_CheckParm("-noise") > 0
                         || env != NULL;
        cg14noise.grain = cg14noise.enabled;
        cg14noise.alpha = parm > 0 ? atoi(myargv[parm + 1])
                        : env != NULL ? atoi(env) : 0;

        if (cg14noise.alpha < 1 || cg14noise.alpha > 255)
        {
            cg14noise.alpha = 8;
        }

        cg14noise.moving = getenv("DOOM_NOISE_MOVE") != NULL;

        cg14noise.smooth = getenv("DOOM_SMOOTH") != NULL
                        || M_CheckParm("-smooth") > 0;

        if (cg14noise.smooth)
        {
            // Not both: grain on top of smoothing would need each
            // pixel looked up twice in the same colour table, and the
            // hardware does one look-up per table per pixel.

            cg14noise.enabled = 1;
            cg14noise.grain = false;
        }
    }

    if (!cg14noise.enabled || cg14.fb_mode != 32)
    {
        return false;
    }

    if (!cg14noise.tables)
    {
        struct mdi_set_xlut xl;
        struct mdi_set_clut cl;
        // With smoothing and grain together there are three entries,
        // all averaging the two copies of the picture but through
        // different pairs of tables: 1/1, 1/2 and 2/2.  Table 2 is the
        // palette made a touch brighter, so the three differ slightly
        // in brightness, and the X plane picks one at random for each
        // pixel.
        unsigned char v[3] = { CG14_NOISE_XLUT_VALUE, 0x56, 0xa6 };

        cg14noise.fd = open("/dev/fb", O_RDWR);

        if (cg14noise.fd < 0)
        {
            cg14noise.enabled = 0;
            return false;
        }

        cg14noise.xp = (byte *) mmap(0, len, PROT_READ | PROT_WRITE,
                                     MAP_SHARED, cg14noise.fd,
                                     MDI_PLANAR_X32_MAP);
        cg14noise.gp = (byte *) mmap(0, len, PROT_READ | PROT_WRITE,
                                     MAP_SHARED, cg14noise.fd,
                                     MDI_PLANAR_G32_MAP);

        // mask: the bits to change (the header says "to preserve",
        // but a mask of 0 changes nothing).

        memset(&xl, 0, sizeof(xl));
        xl.mask = 0xff;
        xl.index = CG14_NOISE_XLUT_INDEX;
        xl.count = 3;
        xl.xbuf = cg14noise.old_xlut;

        {
            unsigned char r[256], g[256], b[256];

            cl.lut = MDI_CLUT1;
            cl.index = 0;
            cl.count = 256;
            cl.alpha = cg14noise.old_a1;
            cl.red = r;
            cl.green = g;
            cl.blue = b;
            ioctl(cg14noise.fd, MDI_GET_CLUT, &cl);
        }

        cl.lut = MDI_CLUT2;
        cl.index = 0;
        cl.count = 256;
        cl.alpha = cg14noise.old_a;
        cl.red = cg14noise.old_r;
        cl.green = cg14noise.old_g;
        cl.blue = cg14noise.old_b;

        if ((void *) cg14noise.xp == MAP_FAILED
         || (void *) cg14noise.gp == MAP_FAILED
         || ioctl(cg14noise.fd, MDI_GET_XLUT, &xl) < 0
         || ioctl(cg14noise.fd, MDI_GET_CLUT, &cl) < 0)
        {
            fprintf(stderr, "I_CG14: -noise: can't get at the look-up "
                            "tables.\n");
            cg14noise.enabled = 0;
            return false;
        }

        cg14noise.seed = 4711;

        for (i = 0; i < 256; ++i)
        {
            cg14noise.seed = cg14noise.seed * 1103515245 + 12345;
            cg14noise.grey[i] = (cg14noise.seed >> 16) & 0xff;
        }

        xl.xbuf = v;

        if (ioctl(cg14noise.fd, MDI_SET_XLUT, &xl) < 0)
        {
            fprintf(stderr, "I_CG14: -noise: can't set the X look-up "
                            "table.\n");
            cg14noise.enabled = 0;
            return false;
        }

        cg14noise.tables = true;
        CG14_NoiseTable(0);
        atexit(CG14_NoiseShutdown);

        printf(!cg14noise.smooth ? "I_CG14: hardware grain, strength %d.\n"
               : cg14noise.grain ? "I_CG14: hardware smoothing with grain, "
                                   "strength %d.\n"
               : "I_CG14: hardware smoothing.\n", cg14noise.alpha);

    }

    if (!cg14noise.rect || px != cg14noise.rx || py != cg14noise.ry
     || w != cg14noise.rw || h != cg14noise.rh)
    {
        CG14_NoiseRectOff();

        cg14noise.rx = px;
        cg14noise.ry = py;
        cg14noise.rw = w;
        cg14noise.rh = h;
        cg14noise.oldx = cg14noise.xp[(size_t) py * cg14.fb_w + px];

        for (y = 0; y < h; ++y)
        {
            byte *g = cg14noise.gp + (size_t) (py + y) * cg14.fb_w + px;

            for (i = 0; i < w && !cg14noise.smooth; ++i)
            {
                cg14noise.seed = cg14noise.seed * 1103515245 + 12345;
                g[i] = (cg14noise.seed >> 16) & 0xff;
            }

            memset(cg14noise.xp + (size_t) (py + y) * cg14.fb_w + px,
                   CG14_NOISE_XLUT_INDEX, w);

            if (cg14noise.smooth && cg14noise.grain)
            {
                CG14_NoiseRow(y);
            }
        }

        cg14noise.rect = true;
    }
    else if (cg14noise.grain)
    {
        // Keep the grain alive: a few rows get new numbers each frame.

        for (i = 0; i < 6; ++i)
        {
            cg14noise.seed = cg14noise.seed * 1103515245 + 12345;
            CG14_NoiseRow((cg14noise.seed >> 16) % h);
        }
    }

    // The colour tables are only ever changed through the driver, which
    // does it during vertical retrace.  Writing the hardware registers
    // directly while the screen is being drawn works, but puts lines of
    // snow across the whole display.

    if (cg14noise.smooth)
    {
        // Table 2 = the game's palette as the X server has loaded it
        // into table 1, at half weight.  Look every frame (cheap), load
        // only when it has changed (waits for retrace).

        static unsigned char last[3][256];
        static boolean have = false;
        unsigned char a[256], r[256], g[256], b[256];
        struct mdi_set_clut cl;

        cl.lut = MDI_CLUT1;
        cl.index = 0;
        cl.count = 256;
        cl.alpha = a;
        cl.red = r;
        cl.green = g;
        cl.blue = b;

        if (ioctl(cg14noise.fd, MDI_GET_CLUT, &cl) == 0
         && (!have || memcmp(last[0], r, 256) != 0
                   || memcmp(last[1], g, 256) != 0
                   || memcmp(last[2], b, 256) != 0))
        {
            memcpy(last[0], r, 256);
            memcpy(last[1], g, 256);
            memcpy(last[2], b, 256);
            have = true;

            memset(a, 128, 256);

            if (cg14noise.grain)
            {
                // Table 1 needs the half weight too, for the entry
                // that takes both copies from it; the X server's own
                // use of the table ignores alpha.

                ioctl(cg14noise.fd, MDI_SET_CLUT, &cl);

                for (i = 0; i < 256; ++i)
                {
                    int d = cg14noise.alpha;

                    r[i] = r[i] + d > 255 ? 255 : r[i] + d;
                    g[i] = g[i] + d > 255 ? 255 : g[i] + d;
                    b[i] = b[i] + d > 255 ? 255 : b[i] + d;
                }
            }

            cl.lut = MDI_CLUT2;
            ioctl(cg14noise.fd, MDI_SET_CLUT, &cl);
        }
    }
    else if (cg14noise.moving)
    {
        // Costs a wait for retrace every frame.

        cg14noise.seed = cg14noise.seed * 1103515245 + 12345;
        CG14_NoiseTable((cg14noise.seed >> 16) & 0xff);
    }

    return true;
}

// -smooth: free anti-aliasing.  The same hardware blend as the grain,
// but the second source is the picture itself, drawn again in the
// green plane one screen pixel down and to the right, and looked up in
// a copy of the same palette.  Every pixel on screen is then the true
// colour average of two neighbours.  The cost is storing the picture
// twice.  Only when no part of the window is cut off; returns false if
// it can't be done.

static boolean CG14_SXSmoothBlit(byte *src, int px, int py, int scale,
                                 int field)
{
    static unsigned int ebuf[CG14_SX_STAGEROW / 4 + 6]
        __attribute__((aligned(8)));
    static unsigned int ebuf2[CG14_SX_STAGEROW / 4 + 6]
        __attribute__((aligned(8)));
    static struct { byte *at; byte b[8]; } edge[SCREENHEIGHT * 4 * 2 + 8];
    int pitch = cg14.fb_w;
    long off = (long) py * pitch + px;
    byte *d = cg14sx.fb + off;
    byte *gd;
    byte *gcpu = cg14noise.gp + off;
    int n = SCREENWIDTH * scale;
    int H = SCREENHEIGHT * scale;
    int head = (4 - (int) ((unsigned long) d & 3)) & 3;
    int longs = (n - head) / 4;
    int so = 8 + ((8 - head) & 7);
    int nwords = (so + n + 7) / 8;
    int nedge = 0;
    int row = 0;
    int y, k, c, j;

    if (cg14sx.gfb == NULL)
    {
        void *v = mmap(0, (size_t) cg14.fb_w * cg14.fb_h,
                       PROT_READ | PROT_WRITE, MAP_PRIVATE, cg14sx.fd,
                       (off_t) cg14noise.gp);

        if (v == MAP_FAILED)
        {
            return false;
        }

        cg14sx.gfb = (byte *) v;
    }

    gd = cg14sx.gfb + off;

    for (y = 0; y < SCREENHEIGHT; ++y)
    {
        byte *sx_s = cg14sx.sxstage + y * CG14_SX_STAGEROW + so;
        uint64_t *o = (uint64_t *) (cg14sx.stage + y * CG14_SX_STAGEROW);
        uint64_t *g = (uint64_t *) ebuf;
        const byte *cs = (const byte *) ebuf + so;

        CG14_ExpandRow(src, ebuf + so / 4, scale, (so & 3) * 8);

        // The pixel before the first: the first again.

        for (j = so - 4; j < so; ++j)
        {
            ((byte *) ebuf)[j] = src[0];
        }

        for (k = 0; k < nwords; ++k)
        {
            *o++ = *g++;
        }

        // And again one byte further along, into a second slot.

        ebuf2[so / 4] = 0;
        CG14_ExpandRow(src, ebuf2 + (so + 1) / 4, scale, ((so + 1) & 3) * 8);
        ((byte *) ebuf2)[so] = src[0];
        o = (uint64_t *) (cg14sx.stage
                          + (SCREENHEIGHT + y) * CG14_SX_STAGEROW);
        g = (uint64_t *) ebuf2;

        for (k = 0; k < nwords + 1; ++k)
        {
            *o++ = *g++;
        }

        for (c = 0; c < longs; c += 32)
        {
            int cnt = longs - c > 32 ? 32 : longs - c;

            CG14_SXMem(sx_s + head + c * 4, CG14_SX_LD(8, cnt - 1, 0));

            for (k = 0; k < scale; ++k)
            {
                if (field < 0 || ((row + k) & 1) == field)
                {
                    CG14_SXMem(d + head + c * 4 + k * pitch,
                               CG14_SX_ST(8, cnt - 1, 0));
                }
            }

            // The same row one byte later, for the green plane, one
            // screen row further down.  (SX can't load longs from an
            // odd address, hence the second staged copy.)

            CG14_SXMem(sx_s + SCREENHEIGHT * CG14_SX_STAGEROW + head + c * 4,
                       CG14_SX_LD(40, cnt - 1, 0));

            for (k = (y == 0 ? -1 : 0); k < scale; ++k)
            {
                if (row + k + 1 < H)
                {
                    CG14_SXMem(gd + head + c * 4 + (k + 1) * pitch,
                               CG14_SX_ST(40, cnt - 1, 0));
                }
            }
        }

        // Odd bytes at each end of each row of both planes, for later.

        for (k = (y == 0 ? -1 : 0); k < scale; ++k)
        {
            int x, i;

            if (k >= 0 && (field < 0 || ((row + k) & 1) == field))
            {
                edge[nedge].at = cg14.fb + (d - cg14sx.fb) + k * pitch;
                i = 0;

                for (x = 0; x < head; ++x)
                {
                    edge[nedge].b[i++] = cs[x];
                }

                for (x = head + longs * 4; x < n; ++x)
                {
                    edge[nedge].b[i++] = cs[x];
                }

                ++nedge;
            }

            if (row + k + 1 < H)
            {
                edge[nedge].at = gcpu + (long) (row + k + 1) * pitch;
                i = 0;

                for (x = 0; x < head; ++x)
                {
                    edge[nedge].b[i++] = cs[x - 1];
                }

                for (x = head + longs * 4; x < n; ++x)
                {
                    edge[nedge].b[i++] = cs[x - 1];
                }

                ++nedge;
            }
        }

        src += SCREENWIDTH;
        d += scale * pitch;
        gd += scale * pitch;
        row += scale;
    }

    while (cg14sx.regs->s_csr & CG14_SX_BUSY)
    {
    }

    if (head > 0 || head + longs * 4 < n)
    {
        for (k = 0; k < nedge; ++k)
        {
            byte *cd = edge[k].at;
            int x, i = 0;

            for (x = 0; x < head; ++x)
            {
                cd[x] = edge[k].b[i++];
            }

            for (x = head + longs * 4; x < n; ++x)
            {
                cd[x] = edge[k].b[i++];
            }
        }
    }

    // DOOM_SXVERIFY: check the green plane copy.

    {
        static int verify = -1;

        if (verify < 0)
        {
            verify = getenv("DOOM_SXVERIFY") != NULL ? 3 : 0;
        }

        if (verify > 0 && field < 0)
        {
            const byte *s0 = src - SCREENWIDTH * SCREENHEIGHT;
            int bad = 0, X, Y;

            for (Y = 0; Y < H; ++Y)
            {
                for (X = 0; X < n; ++X)
                {
                    int sy = (Y < 1 ? 0 : Y - 1) / scale;
                    int sxx = (X < 1 ? 0 : X - 1) / scale;

                    if (gcpu[(long) Y * pitch + X]
                     != s0[sy * SCREENWIDTH + sxx])
                    {
                        ++bad;
                    }
                }
            }

            fprintf(stderr, "I_CG14: smooth verify %dx: %d green pixels "
                            "wrong\n", scale, bad);
            --verify;
        }
    }

    return true;
}

static void CG14_SXInit(void)
{
    sx_cachectrl_t cc;
    // One slot per screen row at up to 4x, for the dithered blit.
    size_t stagelen = CG14_SX_STAGEROW * SCREENHEIGHT * 4;
    void *regs, *fb, *sxstage;
    byte *stage;
    int fd;

    cg14sx.tried = true;

    if (getenv("DOOM_NOSX") != NULL)
    {
        return;
    }

    fd = open("/dev/sx0", O_RDWR);

    if (fd < 0)
    {
        return;
    }

    regs = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd,
                SX_REG_MAP);
    fb = mmap(0, (size_t) cg14.fb_w * cg14.fb_h, PROT_READ | PROT_WRITE,
              MAP_PRIVATE, fd, (off_t) cg14.fb);
    stage = memalign(4096, stagelen);

    if (regs == MAP_FAILED || fb == MAP_FAILED || stage == NULL)
    {
        close(fd);
        return;
    }

    memset(stage, 0, stagelen);

    cc.sc_cmd = SX_PREP_FORSX;
    cc.sc_orig_vaddr = (uint_t) stage;
    cc.sc_len = stagelen;

    if (ioctl(fd, SX_CACHE_CTRL, &cc) < 0)
    {
        close(fd);
        return;
    }

    sxstage = mmap(0, stagelen, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd,
                   (off_t) stage);

    if (sxstage == MAP_FAILED)
    {
        close(fd);
        return;
    }

    // The descriptor stays open: it is our SX context.

    cg14sx.fd = fd;
    cg14sx.fb = (byte *) fb;
    cg14sx.stage = stage;
    cg14sx.sxstage = (byte *) sxstage;
    cg14sx.regs = (volatile struct sx_register_address *) regs;

    printf("I_CG14: using the SX accelerator.\n");
}

// Draw the 320x200 screen with its top left corner at screen position
// (px, py), scaled by 2, 3 or 4, leaving out whatever falls off the
// edges of the screen.  field is -1 to write every screen row, or 0/1 to write
// only the even/odd screen rows (interlacing).  Returns false if SX
// can't be used, in which case nothing has been drawn.


static boolean I_CG14_SXBlit(byte *src, int px, int py, int scale,
                             int field)
{
    int pitch = cg14.fb_w;
    byte *dest = cg14.fb + (long) py * pitch + px;
    volatile struct sx_register_address *sx;
    int x, y;

    if (!cg14sx.tried)
    {
        CG14_SXInit();
    }

    sx = cg14sx.regs;

    // At 1x the CPU's own 8-byte copy is faster (measured), so SX is
    // only used for enlarged pictures.

    if (sx == NULL || scale < 2 || scale > 4)
    {
        return false;
    }

    // The grain or smoothing set up on an earlier frame tells us
    // whether to draw the second copy this time.

    if (!(cg14noise.enabled > 0 && cg14noise.smooth && cg14noise.tables
          && !cg14.clipped
          && CG14_SXSmoothBlit(src, px, py, scale, field)))
    {
        CG14_SXStageBlit(src, px, py, scale, field);
    }

    if (!cg14.clipped)
    {
        CG14_NoiseFrame(px, py, SCREENWIDTH * scale, SCREENHEIGHT * scale);
    }
    else
    {
        CG14_NoiseRectOff();
    }

    // Let SX finish before anything else touches the screen.

    while (sx->s_csr & CG14_SX_BUSY)
    {
    }

    // DOOM_SXVERIFY: read a few frames back and compare (slow).

    {
        static int verify = -1;

        if (verify < 0)
        {
            verify = getenv("DOOM_SXVERIFY") != NULL ? 5 : 0;
        }

        if (verify > 0 && field < 0 && !cg14.clipped)
        {
            int bad = 0;

            for (y = 0; y < SCREENHEIGHT * scale; ++y)
            {
                for (x = 0; x < SCREENWIDTH * scale; ++x)
                {
                    if (dest[y * pitch + x]
                     != src[(y / scale) * SCREENWIDTH + x / scale])
                    {
                        ++bad;
                    }
                }
            }

            fprintf(stderr, "I_CG14: SX verify %dx: %d pixels wrong\n",
                    scale, bad);
            --verify;
        }
    }

    return true;
}

#endif /* __sun && __sparc */

#endif /* #ifndef I_CG14_H */
