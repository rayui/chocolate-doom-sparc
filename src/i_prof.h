//
// SPARCstation 20 port: per-frame time breakdown.  Run with DOOM_PROF=1
// and a table is printed to stderr at exit.
//
// Main thread: I_ProfLap(bucket) charges the time since the previous
// lap to the bucket.  Both wall time and the thread's own CPU time
// (microstate accounting) are kept, so time stolen by other threads
// and processes shows up as the difference.
//

#ifndef I_PROF_H
#define I_PROF_H

enum
{
    PROF_OTHER,       // loop overhead, input
    PROF_TICS,        // game logic
    PROF_SNDUPD,      // S_UpdateSounds
    PROF_DRAW2D,      // status bar, HUD, automap, menu, borders
    PROF_R_SETUP,
    PROF_R_BSP,       // BSP walk + walls
    PROF_R_PLANES,    // floors, ceilings, sky
    PROF_R_MASKED,    // sprites, weapon, masked walls
    PROF_BLIT,        // I_FinishUpdate
    PROF_WIPE,
    PROF_NBUCKETS
};

#if defined(__sun)

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/time.h>
#include <procfs.h>

// Tentative definitions: shared between all objects that include this.

int prof_state;                 // 0 = unknown, 1 = on, -1 = off
long long prof_wall[PROF_NBUCKETS];
long long prof_cpu[PROF_NBUCKETS];
long long prof_lastwall, prof_lastcpu, prof_startwall;
long long prof_frames;
long long prof_music_cpu;       // audio thread: OPL emulation
long long prof_audio_cpu0;      // audio thread CPU at first callback
long long prof_audio_cpu1;      // audio thread CPU at latest callback
long long prof_music_calls;
long long prof_cb_last, prof_cb_max, prof_cb_long, prof_cb_n;   // callback gaps
long long prof_lk_acq_max, prof_lk_acq_sum, prof_lk_hold_max, prof_lk_hold_sum, prof_lk_n;

static void I_ProfReport(void)
{
    static const char *names[PROF_NBUCKETS] =
    {
        "loop overhead, input", "game logic (tics)", "sound positioning",
        "status bar, HUD, menu", "3D: frame setup",
        "3D: BSP walk + walls", "3D: floors/ceilings/sky",
        "3D: sprites + weapon", "copy to screen", "screen wipe",
    };
    double f = (double) prof_frames, total, w, c, mw = 0, mc = 0, audio;
    int i;

    if (prof_frames == 0)
    {
        return;
    }

    total = (double) (prof_lastwall - prof_startwall) / 1e6 / f;
    audio = (double) (prof_audio_cpu1 - prof_audio_cpu0) / 1e6 / f;

    fprintf(stderr, "\nTime per frame over %lld frames "
                    "(%.2f ms = %.1f fps)\n", prof_frames, total,
                    1000.0 / total);
    fprintf(stderr, "%-26s %8s %8s %6s\n", "main thread", "wall ms",
                    "cpu ms", "cpu %");

    for (i = 0; i < PROF_NBUCKETS; ++i)
    {
        w = (double) prof_wall[i] / 1e6 / f;
        c = (double) prof_cpu[i] / 1e6 / f;
        mw += w;
        mc += c;
        fprintf(stderr, "  %-24s %8.2f %8.2f %5.1f%%\n", names[i], w, c,
                        100.0 * c / total);
    }

    fprintf(stderr, "  %-24s %8.2f %8.2f %5.1f%%\n", "main thread total",
                    mw, mc, 100.0 * mc / total);
    fprintf(stderr, "audio thread\n");
    c = (double) prof_music_cpu / 1e6 / f;
    fprintf(stderr, "  %-24s %8s %8.2f %5.1f%%\n", "OPL music synthesis",
                    "", c, 100.0 * c / total);
    fprintf(stderr, "  %-24s %8s %8.2f %5.1f%%\n", "sfx mixing + output",
                    "", audio - c, 100.0 * (audio - c) / total);
    fprintf(stderr, "mixing passes: %lld\n", prof_music_calls);
    fprintf(stderr, "audio callbacks: %lld, longest gap %.1f ms, "
                    "%lld gaps over 35 ms\n", prof_cb_n + 1,
                    prof_cb_max / 1e6, prof_cb_long);
    if (prof_lk_n > 0)
        fprintf(stderr, "audio lock: %lld times, acquire avg %.2f max %.2f ms, "
                        "hold avg %.2f max %.2f ms\n", prof_lk_n,
                        prof_lk_acq_sum / 1e6 / prof_lk_n, prof_lk_acq_max / 1e6,
                        prof_lk_hold_sum / 1e6 / prof_lk_n, prof_lk_hold_max / 1e6);
    fprintf(stderr, "%-26s %8s %8.2f %5.1f%%\n",
                    "not ours (X, daemons, idle)", "",
                    total - mc - audio,
                    100.0 * (total - mc - audio) / total);
}

static void I_ProfInit(void)
{
    long ctl[2];
    int fd;

    if (getenv("DOOM_PROF") == NULL)
    {
        prof_state = -1;
        return;
    }

    // Turn on microstate accounting so gethrvtime() is exact.

    fd = open("/proc/self/ctl", O_WRONLY);

    if (fd >= 0)
    {
        ctl[0] = PCSET;
        ctl[1] = PR_MSACCT;
        write(fd, ctl, sizeof(ctl));
        close(fd);
    }

    prof_state = 1;
}

static void I_ProfLap(int bucket)
{
    long long w, c;

    if (prof_state <= 0)
    {
        if (prof_state == 0)
        {
            I_ProfInit();
        }
        if (prof_state < 0)
        {
            return;
        }
    }

    w = gethrtime();
    c = gethrvtime();

    if (prof_startwall == 0)
    {
        prof_startwall = w;
        atexit(I_ProfReport);
    }
    else
    {
        prof_wall[bucket] += w - prof_lastwall;
        prof_cpu[bucket] += c - prof_lastcpu;
    }

    prof_lastwall = w;
    prof_lastcpu = c;
}

#define I_ProfFrame() (++prof_frames)

// Audio thread, around the music callback.

static long long I_ProfMusicBegin(void)
{
    long long c;

    {
        long long w = gethrtime();

        if (prof_cb_last != 0)
        {
            long long gap = w - prof_cb_last;

            if (gap > prof_cb_max) prof_cb_max = gap;
            if (gap > 35000000) ++prof_cb_long;
            ++prof_cb_n;
        }

        prof_cb_last = w;
    }

    if (prof_state <= 0)
    {
        return 0;
    }

    c = gethrvtime();

    if (prof_audio_cpu0 == 0)
    {
        prof_audio_cpu0 = c;
    }

    return c;
}

static void I_ProfMusicEnd(long long start)
{
    if (prof_state > 0)
    {
        prof_audio_cpu1 = gethrvtime();
        prof_music_cpu += prof_audio_cpu1 - start;
    }
}

#else

#define I_ProfLap(b) ((void) 0)
#define I_ProfFrame() ((void) 0)
#define I_ProfMusicBegin() (0)
#define I_ProfMusicEnd(s) ((void) 0)

#endif

#endif /* #ifndef I_PROF_H */
