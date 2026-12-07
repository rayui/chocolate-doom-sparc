//
// SPARC port: tear avoidance for the cgfourteen, used both
// under X (i_cg14.h) and on the console (i_suncons.h).
//
// Included by i_sparc.h only.
//

#ifndef I_SPARC_VSYNC_H
#define I_SPARC_VSYNC_H

//
// -vsync: tear avoidance.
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
// sparc_vsync_offset (in scan lines, may be negative) shifts where we
// think the beam is, in case the retrace interrupt isn't where
// assumed; the count of torn frames printed on exit says how well it
// is set, and on the console -vsynccal finds it.  sparc_vsync_slack (in
// microseconds) is the allowance for the copy being held up.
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
    int frames, torn;
} vs;

// A retrace seen more than this late or early is not believed, until
// this many in a row have been.

#define VS_LATE_NS   150000
#define VS_LATE_RUN  32
#define VS_EARLY_RUN 4

static void *CG14_VsyncThread(void *arg)
{
    hrtime_t t, pred, err, last = 0;
    int dummy = 0, late_run = 0, early_run = 0;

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
            // A sample that is very late says only that we were kept
            // from running (the kernel does that for some milliseconds
            // every second, and for tens every half minute) and is
            // left out, unless they all are: then the refresh itself
            // has moved.  One that is very early is not believed
            // either until a few more agree with it: after a long
            // hold-up the driver has been seen to wake us a
            // millisecond before the retrace.

            if (err <= -VS_LATE_NS)
            {
                late_run = 0;

                if (++early_run >= VS_EARLY_RUN)
                {
                    vs.phase = t;
                    early_run = 0;
                }
            }
            else if (err < 0)
            {
                vs.phase = t;
                late_run = early_run = 0;
            }
            else if (err < VS_LATE_NS)
            {
                vs.phase = pred + err / 16;
                late_run = early_run = 0;
            }
            else
            {
                early_run = 0;

                if (++late_run >= VS_LATE_RUN)
                {
                    vs.phase = t;
                    late_run = 0;
                }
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
    const sparc_settings_t *set = SPARC_Settings();

    vs.state = -1;

    if (!set->vsync && M_CheckParm("-vsynccal") <= 0)
    {
        return;
    }

    vs.slack = set->vsync_slack * 1000LL;
    vs.frames = vs.torn = 0;

    vs.fd = open("/dev/fb", O_RDWR);

    if (vs.fd < 0)
    {
        return;
    }

    vs.offset_lines = set->vsync_offset;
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

    if (vs.state != 1)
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
// held and must be let go with SDL_SPARC_AudioRelease() after the copy.

extern void SDL_SPARC_AudioHold(void);
extern void SDL_SPARC_AudioRelease(void);

static boolean I_CG14_VsyncWait(int top, int lines, int blank_lines,
                                int total_lines, hrtime_t copy_ns)
{
    hrtime_t d, target;
    int tries;

    for (tries = 0; ; ++tries)
    {
        d = I_CG14_VsyncDelay(top, lines, blank_lines, total_lines,
                              copy_ns);

        if (vs.state != 1)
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

        // Taking the lock can itself take a while if the audio thread
        // is busy mixing, so check that it is still a good moment.

        SDL_SPARC_AudioHold();

        if (tries >= 3
         || I_CG14_VsyncDelay(top, lines, blank_lines, total_lines,
                              copy_ns) == 0)
        {
            return true;
        }

        SDL_SPARC_AudioRelease();
    }
}

#endif /* #ifndef I_SPARC_VSYNC_H */
