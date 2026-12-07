//
// SPARC port: settings.
//
// The settings are kept in a file of the port's own, sparc.cfg, beside
// chocolate-doom.cfg (or the file named after -sparcconfig), one
// "name value" to a line.  If there is none, one is written with
// everything as it starts out.  Those that one might want to change
// for a single run can also be given on the command line, which wins;
// what is given there is not written back to the file.
//
//   in the file                  on the command line
//   sparc_effect 0/1/2            -plain, -smooth, -vsmooth
//   sparc_interlace 0/1           -interlace, -nointerlace
//   sparc_terminal 0/1/2/3        -terminal [green|amber|white],
//                                -noterminal
//   sparc_scanlines 0/1           -scanlines, -noscanlines (terminal mode)
//   sparc_terminal_contrast n     percent; 100 is none
//   sparc_terminal_bright n       percent
//   sparc_terminal_white n        percent
//   sparc_vsync 0/1               -vsync, -novsync
//   sparc_vsync_offset n          scan lines
//   sparc_vsync_slack n           microseconds
//   sparc_console_lines 400/480   (console only)
//   sparc_sx 0/1
//   sparc_snap 0/1                (X only)
//   sparc_direct 0/1              (X only)
//
// Everything is off to begin with but scan lines and the last three.
//
// Included by i_sparc.h, and by the tests.
//

#ifndef I_SPARC_OPT_H
#define I_SPARC_OPT_H

enum
{
    SPARC_FX_NONE,
    SPARC_FX_SMOOTH
};

typedef struct
{
    int effect;             // SPARC_FX_*
    int interlace;
    int terminal;           // 0, or 1 green, 2 amber, 3 white
    int scanlines;
    int terminal_contrast, terminal_bright, terminal_white;
    int vsync, vsync_offset, vsync_slack;
    int console_lines;
    int sx, snap, direct;
    int smooth_vert;        // up and down only:
                            // worked out from effect, not in the file
} sparc_settings_t;

// As the configuration file has them.

static sparc_settings_t sparccfg =
{
    SPARC_FX_NONE, 0, 0, 1, 300, 88, 70, 0, 0, 300, 400, 1, 1, 1
};

static const struct
{
    const char *name;
    int *value;
} sparc_vars[] =
{
    { "sparc_effect",            &sparccfg.effect },
    { "sparc_interlace",         &sparccfg.interlace },
    { "sparc_terminal",          &sparccfg.terminal },
    { "sparc_scanlines",         &sparccfg.scanlines },
    { "sparc_terminal_contrast", &sparccfg.terminal_contrast },
    { "sparc_terminal_bright",   &sparccfg.terminal_bright },
    { "sparc_terminal_white",    &sparccfg.terminal_white },
    { "sparc_vsync",             &sparccfg.vsync },
    { "sparc_vsync_offset",      &sparccfg.vsync_offset },
    { "sparc_vsync_slack",       &sparccfg.vsync_slack },
    { "sparc_console_lines",     &sparccfg.console_lines },
    { "sparc_sx",                &sparccfg.sx },
    { "sparc_snap",              &sparccfg.snap },
    { "sparc_direct",            &sparccfg.direct },
};

// Read sparccfg from the file and write it there; in i_sparc.h.

static void SPARC_LoadSettings(void);
static void SPARC_SaveSettings(void);

// -name turns *v on and -noname turns it off.

static void SPARC_Flag(int *v, char *on, char *off)
{
    *v = *v != 0;

    if (M_CheckParm(on) > 0)
    {
        *v = 1;
    }

    if (M_CheckParm(off) > 0)
    {
        *v = 0;
    }
}

// Put *v back to def if it is out of range.

static void SPARC_Range(int *v, int lo, int hi, int def)
{
    if (*v < lo || *v > hi)
    {
        *v = def;
    }
}

// The settings in force: the file's, then the command line's.

static const sparc_settings_t *SPARC_Settings(void)
{
    static sparc_settings_t s;
    static boolean made = false;
    int plain, smooth, vert, last;

    if (made)
    {
        return &s;
    }

    made = true;
    SPARC_LoadSettings();
    s = sparccfg;

    // Of -plain, -smooth and -vsmooth, the last one given counts.

    plain = M_CheckParm("-plain");
    smooth = M_CheckParm("-smooth");
    vert = M_CheckParm("-vsmooth");

    // In the file, 2 is fast smoothing: up and down only.

    s.smooth_vert = s.effect == 2;

    if (s.effect == 2)
    {
        s.effect = SPARC_FX_SMOOTH;
    }

    if (vert > smooth)
    {
        smooth = vert;
    }

    last = plain > smooth ? plain : smooth;

    if (last > 0)
    {
        s.smooth_vert = last == vert;
        s.effect = last == smooth ? SPARC_FX_SMOOTH : SPARC_FX_NONE;
    }
    else if (s.effect < SPARC_FX_NONE || s.effect > SPARC_FX_SMOOTH)
    {
        s.effect = SPARC_FX_NONE;
    }

    SPARC_Flag(&s.interlace, "-interlace", "-nointerlace");
    // -terminal may be given without a colour: then it is the file's,
    // or green.

    if (s.terminal < 0 || s.terminal > 3)
    {
        s.terminal = 0;
    }

    last = M_CheckParm("-terminal");

    if (last > 0)
    {
        const char *c = last + 1 < myargc ? myargv[last + 1] : "";

        s.terminal = !strcmp(c, "green") ? 1
                   : !strcmp(c, "amber") ? 2
                   : !strcmp(c, "white") ? 3
                   : s.terminal != 0 ? s.terminal : 1;
    }

    if (M_CheckParm("-noterminal") > 0)
    {
        s.terminal = 0;
    }

    SPARC_Flag(&s.scanlines, "-scanlines", "-noscanlines");
    SPARC_Flag(&s.vsync, "-vsync", "-novsync");

    SPARC_Range(&s.terminal_contrast, 20, 2000, 300);
    SPARC_Range(&s.terminal_bright, 10, 100, 88);
    SPARC_Range(&s.terminal_white, 10, 99, 70);
    SPARC_Range(&s.vsync_offset, -1100, 1100, 0);
    SPARC_Range(&s.vsync_slack, 0, 10000, 300);

    if (s.console_lines != 480)
    {
        s.console_lines = 400;
    }

    // Neither smoothing nor interlace with scan lines.

    if (s.terminal && s.scanlines)
    {
        if (s.effect == SPARC_FX_SMOOTH)
        {
            printf("I_SPARC: no smoothing with scan lines.\n");
            s.effect = SPARC_FX_NONE;
        }

        if (s.interlace)
        {
            printf("I_SPARC: no interlace with scan lines.\n");
            s.interlace = 0;
        }
    }

    return &s;
}

// Say so if what was asked for can't be had, because the picture is
// going through SDL and not straight to the framebuffer.

static void SPARC_NotDirect(void)
{
    const sparc_settings_t *s = SPARC_Settings();

    if (s->effect != SPARC_FX_NONE || s->interlace || s->terminal)
    {
        printf("I_SPARC: not drawing directly, so no smoothing, interlace "
               "or scan lines.\n");
    }
}

#endif /* #ifndef I_SPARC_OPT_H */
