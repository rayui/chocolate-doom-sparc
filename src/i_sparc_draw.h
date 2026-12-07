//
// SPARC port: drawing the game screen on the cgfourteen.
//
// One routine, SPARC_Blit(), puts Doom's 320x200 picture on the screen
// enlarged, for both ways of running: in a window under X (i_cg14.h)
// and on the bare console (i_suncons.h).  Each of those describes where
// the picture goes with an sparc_target_t and leaves the rest to this
// file:
//
//  * the copy itself, done by the SX accelerator (i_sparc_sx.h);
//  * rows that haven't changed since the last frame are skipped;
//  * a picture stretched a fifth taller, to the shape Doom was drawn
//    for (see SPARC_RowY());
//  * -interlace: alternate frames write alternate screen rows;
//  * -smooth: smoothing done by the display hardware (see "Smoothing"
//    below);
//  * -terminal: a green, amber or white screen with scan lines (see
//    "Terminal mode").
//
// Included by i_sparc.h only.
//

#ifndef I_SPARC_DRAW_H
#define I_SPARC_DRAW_H

// Where the picture goes.

typedef struct
{
    int fd;             // /dev/fb, for the look-up tables; -1 if none
    byte *pic;          // the plane holding the picture (whole screen):
                        // the 8-bit framebuffer, or the blue plane
    byte *xpl, *gpl;    // X and green planes; NULL unless the board is
                        // in 32-bit mode and effects are possible
    int pitch, lines;   // size of the screen
    int px, py;         // top left corner of the picture
    int xs, ys;         // how many times it is enlarged each way
    boolean tall;       // ... and then made a fifth taller again, to
                        // the shape Doom was drawn for (320x240)
    int vx0, vy0;       // the part of the screen that may be drawn on
    int vx1, vy1;
    boolean own_tables; // we, not an X server, load the colour tables
} sparc_target_t;

// The first screen row of game row y, counted from the top of the
// picture.  A tall picture's game rows are not all the same height: at
// twice the size they are 2, 2, 3, 2 and 3 screen rows, and so on.

static inline int SPARC_RowY(const sparc_target_t *t, int y)
{
    return t->tall ? y * t->ys * 6 / 5 : y * t->ys;
}


static struct
{
    boolean parsed;
    int fx;             // the effect asked for
    boolean vert;       // smoothing: up and down only, where the comb is used
    boolean interlace;
    boolean terminal;   // see "Terminal mode"
    boolean scan;       // terminal mode, with scan lines
    unsigned int field;
} sparcopt;

//
// Terminal mode (-terminal): the picture as a green, amber or white
// screen terminal might show it.
//
//  * Every colour becomes its brightness in the colour of the phosphor
//    (green, amber or white), with the dark end lifted.  This is done
//    to the palette, so it costs nothing.
//  * Scan lines: of every ys screen rows only the upper half is lit,
//    and the rest are left black (colour 0, which is black in every
//    palette the game uses but the tinted ones).  The lines are evenly
//    spaced down the screen whatever the heights of the game rows.
//    With half the rows black it is also the cheapest way to fill the
//    screen.  There is no smoothing or interlace with scan lines.
//  * Without them (sparc_scanlines 0, or -noscanlines) the picture is
//    drawn as usual, only green.
//

static boolean SPARC_Terminal(void)
{
    return SPARC_Settings()->terminal;
}

// Whether screen row Y of the picture is lit.

static inline boolean SPARC_Lit(const sparc_target_t *t, int Y)
{
    return !sparcopt.scan || Y % t->ys < (t->ys + 1) / 2;
}

// How bright a colour is shown goes by its strongest channel, so that
// a saturated colour (the screen flashing red) comes out as bright as
// it looks.  The game's picture is mostly dark, and half the screen
// rows are black, so that brightness is put through a curve that is k
// times as steep as a straight line at the dark end and levels off at
// the bright end: black stays black, and what detail there is gets
// most of the range.
//
// Brightness is shown in the phosphor's colour: green, amber or white.
// On top of that, colours that are
// bright in all channels at once (the middle of a muzzle flash) are
// taken towards white, as an overdriven phosphor is: how far goes by
// the colour's luminance, from none at a threshold to all at full.
//
//   sparc_terminal_contrast   100 k (default 300; 100 is a straight
//                            line)
//   sparc_terminal_bright     the brightest green, as a percentage of
//                            full (default 88)
//   sparc_terminal_white      the luminance at which white starts to
//                            come in, as a percentage (default 70)

// The phosphor's colour at full brightness, by sparc_terminal.

static const byte sparc_phosphor[4][3] =
{
    { 255, 255, 255 },
    { 32, 255, 32 },        // green
    { 255, 150, 0 },        // amber
    { 255, 255, 255 }       // white
};

static void SPARC_TerminalPalette(SDL_Color *palette)
{
    static byte green[256], white[256];
    static boolean made = false;
    int i;

    if (!made)
    {
#ifndef SPARC_SX_EMULATE
        const sparc_settings_t *set = SPARC_Settings();
        double k = set->terminal_contrast / 100.0;
        double b = set->terminal_bright / 100.0;
        double p = set->terminal_white / 100.0;

        for (i = 0; i < 256; ++i)
        {
            double t = i / 255.0;

            green[i] = (byte) (255.0 * b * (1.0 - pow(1.0 - t, k)) + 0.5);
            white[i] = (byte) (t <= p ? 0 : 255.0 * (t - p) / (1.0 - p));
        }
#endif

        made = true;
    }

    for (i = 0; i < 256; ++i)
    {
        int r = palette[i].r, g = palette[i].g, b = palette[i].b;
        int most = r > g ? (r > b ? r : b) : (g > b ? g : b);
        int w = white[(r * 77 + g * 150 + b * 29) >> 8];

        const byte *ph = sparc_phosphor[SPARC_Settings()->terminal];
        int level = green[most];

        r = ph[0] * level / 255;
        g = ph[1] * level / 255;
        b = ph[2] * level / 255;

        palette[i].r = (Uint8) (r + (255 - r) * w / 255);
        palette[i].g = (Uint8) (g + (255 - g) * w / 255);
        palette[i].b = (Uint8) (b + (255 - b) * w / 255);
    }
}

static void SPARC_Options(void)
{
    const sparc_settings_t *set;

    if (sparcopt.parsed)
    {
        return;
    }

    sparcopt.parsed = true;

    // One effect or the other: see "Effects".

    set = SPARC_Settings();
    sparcopt.fx = set->effect;
    sparcopt.vert = set->smooth_vert;
    sparcopt.interlace = set->interlace;
    sparcopt.terminal = set->terminal;
    sparcopt.scan = set->terminal && set->scanlines;
}

// Which screen rows to write this frame: -1 for all, or 0 / 1 for the
// even / odd ones when interlacing.

static int SPARC_NextField(void)
{
    return sparcopt.interlace ? (int) (sparcopt.field++ & 1) : -1;
}

//
// Smoothing.
//
// With the board in 32-bit mode the picture uses only one byte of each
// pixel (the blue one, as an index into colour table 1).  The
// cgfourteen can blend two sources per pixel on the way to the screen,
// and the X byte of each pixel picks which, through the X look-up
// table.  We point X look-up entry 1 at "blue byte through table 1,
// blended with green byte through table 2", and mark the pixels to be
// blended by setting their X bytes to 1.  The weight of the first
// source is the alpha in table 2, out of 128.
//
//  * The green plane gets a second copy of the picture,
//    moved by half a game pixel, and table 2 is the palette again at
//    half weight, so each pixel is the true-colour average of two
//    neighbours.  The cost is storing the picture a second time.
//
//    Where a game pixel is 4 screen pixels across and at least 2 down
//    (the console) it is done another way, called the "comb" here.
//    The upper screen rows of each game row are blended with the game
//    row above; in the lower ones the second copy is A A n n, n being
//    the pixel to the right, so that the right half of each pixel is
//    its average with that neighbour: A A B B becomes A A ab ab B B.
//    (Two columns at a time, not one: a monitor that takes the
//    console's 400-line mode for 720x400 text samples the 1280 pixels
//    of a line 720 times, and single columns come and go.)
//
//    Fast smoothing (sparc_effect 2, -vsmooth) is the comb without
//    the sideways blend: the lower screen rows are left as they are,
//    which saves making and storing their second copy.  Elsewhere it
//    is the same as smoothing.
//
// The tables are only ever changed through the driver, which does it
// during vertical retrace.  Writing the hardware registers directly
// while the screen is being drawn works, but puts lines of snow across
// the whole display.  Everything changed is put back on exit.
//

#define SPARC_XLUT_PLAIN 0x44    // blue byte through table 1
#define SPARC_XLUT_BLEND 0x66    // ... blended with green through table 2

static struct
{
    boolean failed;         // can't be done; stop trying
    int fd;
    int mode;               // what the tables are set up for
    boolean own;
    byte old_xlut[2];
    byte old_clut[4][256];  // table 2 as we found it: a, r, g, b

    byte pal[3][256];       // the palette, for smoothing
    boolean pal_valid, pal_loaded;

    // The marked rectangle.

    boolean marked;
    byte *xpl, *gpl;
    int pitch;
    int rx, ry, rw, rh;
    int kind;               // which of its rows are blended
    byte plain;             // X byte of a pixel that isn't
} sparcfx;

// The weight of the first source, as the board counts it: 128 is all
// of it, and so is anything above (the board stores those as 255, and
// nothing is blended).  Half and half is 64.

#define SPARC_FX_FULL 128

static void SPARC_FxSetClut2(byte *a, byte *r, byte *g, byte *b)
{
    struct mdi_set_clut cl;

    cl.lut = MDI_CLUT2;
    cl.index = 0;
    cl.count = 256;
    cl.alpha = a;
    cl.red = r;
    cl.green = g;
    cl.blue = b;
    ioctl(sparcfx.fd, MDI_SET_CLUT, &cl);
}

// Load the palette into table 2 if smoothing needs it there.

static void SPARC_FxSyncPalette(void)
{
    byte a[256];

    if (sparcfx.mode != SPARC_FX_SMOOTH || !sparcfx.pal_valid
     || sparcfx.pal_loaded)
    {
        return;
    }

    memset(a, SPARC_FX_FULL / 2, 256);
    SPARC_FxSetClut2(a, sparcfx.pal[0], sparcfx.pal[1], sparcfx.pal[2]);
    sparcfx.pal_loaded = true;
}

// Tell us what colour table 1 holds.  Cheap if nothing has changed.

static void SPARC_FxPalette(const byte *r, const byte *g, const byte *b)
{
    if (sparcfx.pal_valid && memcmp(sparcfx.pal[0], r, 256) == 0
     && memcmp(sparcfx.pal[1], g, 256) == 0
     && memcmp(sparcfx.pal[2], b, 256) == 0)
    {
        return;
    }

    memcpy(sparcfx.pal[0], r, 256);
    memcpy(sparcfx.pal[1], g, 256);
    memcpy(sparcfx.pal[2], b, 256);
    sparcfx.pal_valid = true;
    sparcfx.pal_loaded = false;

    SPARC_FxSyncPalette();
}

// Give the marked rectangle its old X bytes back.

static void SPARC_FxUnmark(void)
{
    int y;

    if (!sparcfx.marked)
    {
        return;
    }

    for (y = 0; y < sparcfx.rh; ++y)
    {
        memset(sparcfx.xpl + (size_t) (sparcfx.ry + y) * sparcfx.pitch
                + sparcfx.rx, sparcfx.plain, sparcfx.rw);
    }

    sparcfx.marked = false;
}

static void SPARC_FxXlut(byte *values, boolean get)
{
    struct mdi_set_xlut xl;

    // mask: the bits to change (the header says "to preserve", but a
    // mask of 0 changes nothing).

    memset(&xl, 0, sizeof(xl));
    xl.mask = 0xff;
    xl.index = sparcfx.own ? 0 : 1;
    xl.count = sparcfx.own ? 2 : 1;
    xl.xbuf = sparcfx.own ? values : values + 1;
    ioctl(sparcfx.fd, get ? MDI_GET_XLUT : MDI_SET_XLUT, &xl);
}

// Put the look-up tables back.  Safe to call more than once.

static void SPARC_FxShutdown(void)
{
    SPARC_FxUnmark();

    if (sparcfx.mode == SPARC_FX_NONE)
    {
        return;
    }

    sparcfx.mode = SPARC_FX_NONE;

    SPARC_FxXlut(sparcfx.old_xlut, false);
    SPARC_FxSetClut2(sparcfx.old_clut[0], sparcfx.old_clut[1],
                    sparcfx.old_clut[2], sparcfx.old_clut[3]);
}

// Set the look-up tables up for an effect.  Returns false if it can't
// be done.

static boolean SPARC_Comb(const sparc_target_t *t);

static boolean SPARC_FxTables(const sparc_target_t *t, int mode)
{
    static boolean at_exit = false;
    byte xlut[2] = { SPARC_XLUT_PLAIN, SPARC_XLUT_BLEND };
    struct mdi_set_xlut xl;
    struct mdi_set_clut cl;

    if (sparcfx.mode == mode && sparcfx.fd == t->fd)
    {
        return true;
    }

    SPARC_FxShutdown();

    sparcfx.fd = t->fd;
    sparcfx.own = t->own_tables;

    // An X server keeps entry 0 for itself.

    memset(&xl, 0, sizeof(xl));
    xl.index = 0;
    xl.count = 2;
    xl.xbuf = sparcfx.old_xlut;

    cl.lut = MDI_CLUT2;
    cl.index = 0;
    cl.count = 256;
    cl.alpha = sparcfx.old_clut[0];
    cl.red = sparcfx.old_clut[1];
    cl.green = sparcfx.old_clut[2];
    cl.blue = sparcfx.old_clut[3];

    if (ioctl(t->fd, MDI_GET_XLUT, &xl) < 0
     || ioctl(t->fd, MDI_GET_CLUT, &cl) < 0)
    {
        fprintf(stderr, "I_SPARC: can't get at the look-up tables; no "
                        "smoothing.\n");
        return false;
    }

    sparcfx.mode = mode;
    SPARC_FxXlut(xlut, false);

    if (!at_exit)
    {
        atexit(SPARC_FxShutdown);
        at_exit = true;
    }

    sparcfx.pal_loaded = false;
    printf("I_SPARC: hardware smoothing%s.\n",
           sparcopt.vert && SPARC_Comb(t) ? ", up and down only" : "");

    return true;
}

// Mark the picture's pixels for blending: every row but the first.
// With the comb (1), all but the upper half of the first game row's;
// with the up-and-down one (2), only the upper half of each game
// row's, bar the first's.

static void SPARC_FxMark(const sparc_target_t *t, int mode, int comb)
{
    int kind = mode | (comb << 12) | (sparcopt.scan << 5) | (t->tall << 6)
             | (t->ys << 8);
    int w = SCREENWIDTH * t->xs;
    int h = SPARC_RowY(t, SCREENHEIGHT);
    int y, k;

    if (sparcfx.marked && sparcfx.xpl == t->xpl && sparcfx.rx == t->px
     && sparcfx.ry == t->py && sparcfx.rw == w && sparcfx.rh == h
     && sparcfx.kind == kind)
    {
        return;
    }

    SPARC_FxUnmark();

    sparcfx.xpl = t->xpl;
    sparcfx.gpl = t->gpl;
    sparcfx.pitch = t->pitch;
    sparcfx.rx = t->px;
    sparcfx.ry = t->py;
    sparcfx.rw = w;
    sparcfx.rh = h;
    sparcfx.kind = kind;
    sparcfx.plain = t->xpl[(size_t) t->py * t->pitch + t->px];

    for (y = 0; y < SCREENHEIGHT; ++y)
    {
        int row = SPARC_RowY(t, y);
        int rh = SPARC_RowY(t, y + 1) - row;
        int from = mode != SPARC_FX_SMOOTH ? 0
                 : comb == 2 ? (y == 0 ? rh : 0)
                 : comb && y == 0 ? rh / 2
                 : y > 0 ? 0 : 1;
        int to = mode == SPARC_FX_SMOOTH && comb == 2 ? rh / 2 : rh;

        for (k = from; k < to; ++k)
        {
            if (!SPARC_Lit(t, row + k))
            {
                continue;
            }

            memset(t->xpl + (size_t) (t->py + row + k) * t->pitch + t->px,
                   1, w);
        }
    }

    sparcfx.marked = true;
}

//
// Enlarging a row sideways on the CPU.
//
// Writes the row to out (4-byte aligned), each pixel scale times.  If
// sh is not zero the row starts sh bits (8, 16 or 24) into out, for a
// picture that doesn't start on a 4-byte boundary on screen; the bits
// before it are left zero.  comb (scale 4 only): the last two of each
// pixel are the pixel to its right instead.
//

static inline __attribute__((always_inline)) void
SPARC_ExpandBody(const byte *src, unsigned int *out, int scale,
                const int sh, const boolean shifted, const boolean comb)
{
    unsigned int prev = 0;
    int x;

#define SPARC_EMIT(w) \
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

            SPARC_EMIT((a * 0x01010100) | b);
            SPARC_EMIT((b * 0x01010000) | (c * 0x0101));
            SPARC_EMIT((c << 24) | (d * 0x010101));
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

            SPARC_EMIT(((hi & 0xff00) << 16) | ((hi & 0xff00) << 8)
                      | ((hi & 0xff) << 8) | (hi & 0xff));
            SPARC_EMIT(((lo & 0xff00) << 16) | ((lo & 0xff00) << 8)
                      | ((lo & 0xff) << 8) | (lo & 0xff));
        }
    }
    else if (scale == 4 && ((unsigned long) src & 3) == 0 && !comb)
    {
        const unsigned int *w = (const unsigned int *) src;

        for (x = 0; x < SCREENWIDTH / 4; ++x)
        {
            unsigned int v = *w++;
            unsigned int t;

            t = v >> 24;          t |= t << 8; SPARC_EMIT(t | (t << 16));
            t = (v >> 16) & 0xff; t |= t << 8; SPARC_EMIT(t | (t << 16));
            t = (v >> 8) & 0xff;  t |= t << 8; SPARC_EMIT(t | (t << 16));
            t = v & 0xff;         t |= t << 8; SPARC_EMIT(t | (t << 16));
        }
    }
    else if (scale == 4 && comb)
    {
        unsigned int a = src[0];

        for (x = 1; x < SCREENWIDTH; ++x)
        {
            unsigned int nx = src[x];

            SPARC_EMIT((a << 24) | (a << 16) | (nx << 8) | nx);
            a = nx;
        }

        SPARC_EMIT(a * 0x01010101);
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
            SPARC_EMIT(tmp[x]);
        }
    }

    if (shifted)
    {
        *out = prev << (32 - sh);
    }

#undef SPARC_EMIT
}

static void SPARC_ExpandRow(const byte *src, unsigned int *out, int scale,
                           int sh, boolean comb)
{
    if (comb)
    {
        SPARC_ExpandBody(src, out, scale, sh, sh != 0, true);
    }
    else if (sh == 0)
    {
        SPARC_ExpandBody(src, out, scale, 0, false, 0);
    }
    else
    {
        SPARC_ExpandBody(src, out, scale, sh, true, 0);
    }
}

//
// A picture that is a whole multiple of 320x240 (aspect_ratio_correct),
// drawn by the CPU: for the frames that have to go through SDL.
//

static boolean SPARC_TallMode(const screen_mode_t *mode)
{
    int xs = mode->width / SCREENWIDTH;

    return xs >= 1 && xs <= 4 && mode->width == SCREENWIDTH * xs
        && mode->height == SCREENHEIGHT * xs * 6 / 5;
}

static boolean SPARC_DrawTall(const screen_mode_t *mode, const byte *src,
                             byte *dest, int pitch)
{
    static unsigned int line[SCREENWIDTH * 4 / 4 + 2];
    sparc_target_t t;
    int y, k;

    if (!SPARC_TallMode(mode))
    {
        return false;
    }

    t.xs = t.ys = mode->width / SCREENWIDTH;
    t.tall = true;

    for (y = 0; y < SCREENHEIGHT; ++y, src += SCREENWIDTH)
    {
        int row = SPARC_RowY(&t, y);
        int rh = SPARC_RowY(&t, y + 1) - row;

        SPARC_ExpandRow(src, line, t.xs, 0, false);

        for (k = 0; k < rh; ++k)
        {
            memcpy(dest + (size_t) (row + k) * pitch, line, mode->width);
        }
    }

    return true;
}

//
// The blit.
//

static struct
{
    boolean full;           // draw every row next time
    boolean have_last;
    sparc_target_t last;     // what the screen holds was drawn for this
    int last_fx;
    byte prev[SCREENWIDTH * SCREENHEIGHT];
    byte pending[SCREENHEIGHT];     // 1 + the field that is still stale
    hrtime_t row_time[SCREENHEIGHT];    // when each row went out (vsync)
} sparcdraw;

// The screen no longer shows what we last drew.

static void SPARC_Invalidate(void)
{
    sparcdraw.full = true;
}

// Whether the comb is used for this target: smoothing, 4 across, and
// at least 2 down (the upper half of each game row's screen rows, in
// whole rows, is blended with the game row above, the rest sideways).

static boolean SPARC_Comb(const sparc_target_t *t)
{
    return sparcopt.fx == SPARC_FX_SMOOTH && t->xs == 4 && t->ys >= 2;
}

// Draw the 320x200 screen at src as the target describes, leaving out
// whatever falls outside the part that may be drawn on.  field is -1 to
// write every screen row, or 0 / 1 for only the even / odd ones.
// Returns false, having drawn nothing, if it can't be done this way.

static boolean SPARC_Blit(const sparc_target_t *t, const byte *src, int field)
{
    static unsigned int ebuf[SPARC_SX_STAGEROW / 4 + 8]
        __attribute__((aligned(8)));
    static unsigned int ebuf2[SPARC_SX_STAGEROW / 4 + 8]
        __attribute__((aligned(8)));
    static unsigned int tbuf[SPARC_SX_STAGEROW / 4 + 8]
        __attribute__((aligned(8)));
    static struct { byte *at; byte b[8]; } edge[SCREENHEIGHT * 10];
    int w = SCREENWIDTH * t->xs, h = SPARC_RowY(t, SCREENHEIGHT);
    int pitch = t->pitch;
    int cx0 = t->px < t->vx0 ? t->vx0 - t->px : 0;
    int cx1 = t->px + w > t->vx1 ? t->vx1 - t->px : w;
    int n = cx1 - cx0;
    boolean clipped = n != w || t->py < t->vy0 || t->py + h > t->vy1;
    size_t off = (size_t) t->py * pitch + t->px + cx0;
    size_t len = (size_t) pitch * t->lines;
    byte *d, *gd = NULL;
    boolean comb, vert, diag, widen, full;
    boolean term = sparcopt.scan;
    int fx, head, longs, so, nwords, nedge = 0;
    int y, k, c, q;

    if (!SPARC_SXInit() || t->xs < 2 || t->xs > 4 || t->ys < 1 || t->ys > 4)
    {
        return false;
    }

    d = SPARC_SXView(t->pic, len);

    if (d == NULL)
    {
        return false;
    }

    // Nothing worth drawing in a sliver.

    if (n < 8)
    {
        return true;
    }

    d += off;

    // The effects need the whole picture on screen.

    fx = clipped || sparcfx.failed || t->fd < 0 || t->xpl == NULL
      || t->gpl == NULL ? SPARC_FX_NONE : sparcopt.fx;
    comb = SPARC_Comb(t);
    vert = comb && sparcopt.vert;

    if (fx == SPARC_FX_SMOOTH)
    {
        gd = SPARC_SXView(t->gpl, len);

        if (gd == NULL)
        {
            fx = SPARC_FX_NONE;
        }
        else
        {
            gd += off;
        }
    }

    // The second copy is moved down a screen row, and without the comb
    // one screen pixel to the right as well.

    diag = fx == SPARC_FX_SMOOTH && !comb;

    full = sparcdraw.full || !sparcdraw.have_last
        || memcmp(&sparcdraw.last, t, sizeof(*t)) != 0
        || sparcdraw.last_fx != fx;


    // Terminal mode: black out the rows that stay unlit.

    if (term && full)
    {
        SPARC_SXWait();

        for (y = 0; y < SCREENHEIGHT; ++y)
        {
            int row = SPARC_RowY(t, y);
            int rh = SPARC_RowY(t, y + 1) - row;

            for (k = 0; k < rh; ++k)
            {
                int Y = row + k;

                if (!SPARC_Lit(t, Y) && t->py + Y >= t->vy0
                 && t->py + Y < t->vy1)
                {
                    memset(t->pic + off + (size_t) Y * pitch, 0, n);
                }
            }
        }
    }

    // The odd bytes before the first whole long on screen and after
    // the last are written by the CPU.

    head = (4 - (int) ((unsigned long) d & 3)) & 3;
    longs = (n - head) / 4;

    // Two ways to get a row into SX's registers as longs.  Enlarged
    // four times and starting on a long, SX can load the row a byte to
    // a register and widen each itself.  Otherwise the CPU enlarges the
    // row into the staging buffer, placed so that the longs start on an
    // 8-byte boundary there, and SX loads that.

    widen = t->xs == 4 && head == 0 && n == w && !diag;
    so = 8 + ((8 - head) & 7);
    nwords = (so + n + 7) / 8;

    for (y = 0; y < SCREENHEIGHT; ++y, src += SCREENWIDTH)
    {
        int row = SPARC_RowY(t, y);
        int rh = SPARC_RowY(t, y + 1) - row;     // this row's height
        int nh = y + 1 < SCREENHEIGHT           // and the next one's
               ? SPARC_RowY(t, y + 2) - row - rh : 0;
        byte *slot = sparcsx.stage + y * SPARC_SX_STAGEROW;
        byte *sslot = sparcsx.stage_view + y * SPARC_SX_STAGEROW;
        byte *prev = sparcdraw.prev + y * SCREENWIDTH;
        boolean changed;
        int parity = -1;        // which screen rows to write; -1 = all

        sparcdraw.row_time[y] = 0;

        // Skip source rows that are entirely off the screen.

        if (t->py + row + rh <= t->vy0 || t->py + row >= t->vy1)
        {
            continue;
        }

        changed = full || memcmp(src, prev, SCREENWIDTH) != 0;

        if (changed)
        {
            memcpy(prev, src, SCREENWIDTH);

            if (field >= 0 && !full)
            {
                parity = field;
                sparcdraw.pending[y] = 1 + !field;
            }
            else
            {
                sparcdraw.pending[y] = 0;
            }
        }
        else if (sparcdraw.pending[y] != 0)
        {
            // The other field of a row that changed last frame.  The
            // row is still in the staging buffer.

            parity = sparcdraw.pending[y] - 1;
            sparcdraw.pending[y] = 0;
        }
        else
        {
            continue;
        }

        if (!changed)
        {
        }
        else if (widen)
        {
            if (((unsigned long) src & 7) == 0)
            {
                uint64_t *o = (uint64_t *) slot;
                const uint64_t *g = (const uint64_t *) src;

                for (k = 0; k < SCREENWIDTH / 8; ++k)
                {
                    o[k] = g[k];
                }
            }
            else
            {
                memcpy(slot, src, SCREENWIDTH);
            }
        }
        else
        {
            uint64_t *o = (uint64_t *) slot;
            uint64_t *g = (uint64_t *) ebuf;

            if (cx0 == 0)
            {
                ebuf[so / 4] = 0;
                SPARC_ExpandRow(src, ebuf + so / 4, t->xs, (so & 3) * 8,
                               false);
            }
            else
            {
                SPARC_ExpandRow(src, tbuf, t->xs, 0, false);
                memcpy((byte *) ebuf + so, (byte *) tbuf + cx0, n);
            }

            // The pixel before the first: the first again.

            for (k = so - 4; k < so; ++k)
            {
                ((byte *) ebuf)[k] = src[0];
            }

            for (k = 0; k < nwords; ++k)
            {
                *o++ = *g++;
            }

            if (comb && fx == SPARC_FX_SMOOTH && !vert)
            {
                // And again as A A n n, into a second slot.

                o = (uint64_t *) (slot + SCREENHEIGHT * SPARC_SX_STAGEROW);
                g = (uint64_t *) ebuf2;

                ebuf2[so / 4] = 0;
                SPARC_ExpandRow(src, ebuf2 + so / 4, t->xs, (so & 3) * 8,
                               true);

                for (k = 0; k < nwords; ++k)
                {
                    *o++ = *g++;
                }
            }
            else if (diag)
            {
                // And again one byte further along, into a second
                // slot: SX can't load longs from an odd address.

                o = (uint64_t *) (slot + SCREENHEIGHT * SPARC_SX_STAGEROW);
                g = (uint64_t *) ebuf2;

                ebuf2[so / 4] = 0;
                SPARC_ExpandRow(src, ebuf2 + (so + 1) / 4, t->xs,
                               ((so + 1) & 3) * 8, 0);
                ((byte *) ebuf2)[so] = src[0];

                for (k = 0; k < nwords + 1; ++k)
                {
                    *o++ = *g++;
                }
            }
        }

        if (vs.state == 1)
        {
            sparcdraw.row_time[y] = gethrtime();
        }

        for (c = 0; c < longs; c += 32)
        {
            int cnt = (longs - c > 32 ? 32 : longs - c) - 1;
            int reg = 8;

            if (!widen)
            {
                SPARC_SXMem(sslot + so + head + c * 4, SPARC_SX_LD(8, cnt));
            }
            else
            {
                // A -> A A A A in R72..R103 (and 0 0 A A in R40..R71).

                SPARC_SXMem(sslot + c, SPARC_SX_LDB(8, 31));
                SPARC_SXOp(SPARC_SX_SLLI(8, 8, 40, 15));
                SPARC_SXOp(SPARC_SX_SLLI(24, 8, 56, 15));
                SPARC_SXOp(SPARC_SX_ORV(8, 40, 40, 15));
                SPARC_SXOp(SPARC_SX_ORV(24, 56, 56, 15));
                SPARC_SXOp(SPARC_SX_SLLI(40, 16, 72, 15));
                SPARC_SXOp(SPARC_SX_SLLI(56, 16, 88, 15));
                SPARC_SXOp(SPARC_SX_ORV(40, 72, 72, 15));
                SPARC_SXOp(SPARC_SX_ORV(56, 88, 88, 15));
                reg = 72;
            }

            for (k = 0; k < rh; ++k)
            {
                if (SPARC_Lit(t, row + k)
                 && (parity < 0 || ((row + k) & 1) == parity)
                 && t->py + row + k >= t->vy0 && t->py + row + k < t->vy1)
                {
                    SPARC_SXMem(d + (size_t) (row + k) * pitch + head + c * 4,
                               SPARC_SX_ST(reg, cnt));
                }
            }

            // The second copy, when the row has changed.

            if (!changed || fx != SPARC_FX_SMOOTH)
            {
            }
            else if (comb)
            {
                int sreg = 40;

                // Under the upper half of the next game row, as it is.

                for (k = 0; k < nh / 2; ++k)
                {
                    SPARC_SXMem(gd + (size_t) (row + rh + k) * pitch
                                + head + c * 4, SPARC_SX_ST(reg, cnt));
                }

                // Under the lower half of this one, as A A n n.

                if (vert)
                {
                }
                else if (!widen)
                {
                    SPARC_SXMem(sslot + SCREENHEIGHT * SPARC_SX_STAGEROW
                                + so + head + c * 4, SPARC_SX_LD(40, cnt));
                }
                else
                {
                    // R40.. still holds 0 0 A A for each pixel of the
                    // chunk.  Move it up to A A 0 0 in R8.. and OR in
                    // the next pixel's; the last one's neighbour is
                    // the first of the next chunk (itself, at the
                    // row's end), fetched through R104.

                    SPARC_SXOp(SPARC_SX_SLLI(40, 16, 8, 15));
                    SPARC_SXOp(SPARC_SX_SLLI(56, 16, 24, 15));
                    SPARC_SXOp(SPARC_SX_ORV(41, 8, 8, 15));
                    SPARC_SXOp(SPARC_SX_ORV(57, 24, 24, 14));
                    SPARC_SXMem(sslot + (c + 32 < SCREENWIDTH ? c + 32
                                                              : c + 31),
                                SPARC_SX_LDB(104, 0));
                    SPARC_SXOp(SPARC_SX_SLLI(104, 8, 105, 0));
                    SPARC_SXOp(SPARC_SX_ORV(104, 105, 104, 0));
                    SPARC_SXOp(SPARC_SX_ORV(104, 39, 39, 0));
                    sreg = 8;
                }

                for (k = rh / 2; !vert && k < rh; ++k)
                {
                    SPARC_SXMem(gd + (size_t) (row + k) * pitch
                                + head + c * 4, SPARC_SX_ST(sreg, cnt));
                }
            }
            else
            {
                SPARC_SXMem(sslot + SCREENHEIGHT * SPARC_SX_STAGEROW + so
                            + head + c * 4, SPARC_SX_LD(40, cnt));

                for (k = 1; k <= rh; ++k)
                {
                    if (row + k < h)
                    {
                        SPARC_SXMem(gd + (size_t) (row + k) * pitch + head
                                    + c * 4, SPARC_SX_ST(40, cnt));
                    }
                }
            }
        }

        if (head == 0 && head + longs * 4 == n)
        {
            continue;
        }

        // Note the odd bytes at each end for later: touching the screen
        // while SX is busy makes the CPU wait for it.  (Never with
        // widen, so the enlarged row is in the staging slot.)

        for (k = 0; k < rh * 3; ++k)
        {
            const byte *cs = slot + so;
            int r = k < rh ? k : comb ? k : k - rh + 1;
            int j = 0;

            if (k >= rh * 2)
            {
                // The comb's sideways copy, under the lower half of
                // this game row.

                r = k - rh * 2;

                if (!changed || fx != SPARC_FX_SMOOTH || !comb
                 || r < rh / 2 || vert)
                {
                    continue;
                }

                edge[nedge].at = t->gpl + off + (size_t) (row + r) * pitch;
                cs += SCREENHEIGHT * SPARC_SX_STAGEROW;
            }
            else if (k < rh)
            {
                if (!SPARC_Lit(t, row + r)
                 || (parity >= 0 && ((row + r) & 1) != parity)
                 || t->py + row + r < t->vy0 || t->py + row + r >= t->vy1)
                {
                    continue;
                }

                edge[nedge].at = t->pic + off + (size_t) (row + r) * pitch;
            }
            else
            {
                // Second copy: one row down, or with the comb under
                // the upper half of the next game row, and not moved
                // sideways.

                if (!changed || fx != SPARC_FX_SMOOTH
                 || (comb && r >= rh + nh / 2) || row + r >= h)
                {
                    continue;
                }

                edge[nedge].at = t->gpl + off + (size_t) (row + r) * pitch;
                cs -= comb ? 0 : 1;
            }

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

    SPARC_SXWait();

    for (k = 0; k < nedge; ++k)
    {
        byte *cd = edge[k].at;
        int j = 0;

        for (q = 0; q < head; ++q)
        {
            cd[q] = edge[k].b[j++];
        }

        for (q = head + longs * 4; q < n; ++q)
        {
            cd[q] = edge[k].b[j++];
        }
    }

    sparcdraw.full = false;
    sparcdraw.have_last = true;
    sparcdraw.last = *t;
    sparcdraw.last_fx = fx;

    // Now that both copies are on the screen, have them blended.

    if (fx == SPARC_FX_NONE)
    {
        SPARC_FxUnmark();
    }
    else if (!SPARC_FxTables(t, fx))
    {
        sparcfx.failed = true;
        sparcdraw.full = true;
        fx = SPARC_FX_NONE;
    }
    else
    {
        if (fx == SPARC_FX_SMOOTH && !t->own_tables)
        {
            // Table 2 follows whatever the X server has in table 1.

            byte a[256], r[256], g[256], b[256];
            struct mdi_set_clut cl;

            cl.lut = MDI_CLUT1;
            cl.index = 0;
            cl.count = 256;
            cl.alpha = a;
            cl.red = r;
            cl.green = g;
            cl.blue = b;

            if (ioctl(t->fd, MDI_GET_CLUT, &cl) == 0)
            {
                SPARC_FxPalette(r, g, b);
            }
        }

        SPARC_FxSyncPalette();
        SPARC_FxMark(t, fx, vert ? 2 : comb);
    }

    return true;
}

//
// The cgsix's accelerator (GX) can't enlarge anything, but it copies
// one part of the screen to another four times faster than the CPU can
// store there.  So the CPU stores the first screen row of each game
// row and has GX copy it to the rest.
//
// The driver gives every process that maps the accelerator registers
// its own set of them, switched in when the process touches them, so
// none of this disturbs the X server's drawing.
//

#define SPARC_GX_MODE    0x04
#define SPARC_GX_CLIP    0x08
#define SPARC_GX_STATUS  0x10
#define SPARC_GX_BLIT    0x18
#define SPARC_GX_X0      0x80    // source corners 0 and 1,
#define SPARC_GX_Y0      0x84    // destination corners 2 and 3
#define SPARC_GX_X1      0x90
#define SPARC_GX_Y1      0x94
#define SPARC_GX_X2      0xa0
#define SPARC_GX_Y2      0xa4
#define SPARC_GX_X3      0xb0
#define SPARC_GX_Y3      0xb4
#define SPARC_GX_OFFX    0xc0
#define SPARC_GX_OFFY    0xc4
#define SPARC_GX_CMINX   0xe0
#define SPARC_GX_CMINY   0xe4
#define SPARC_GX_CMAXX   0xf0
#define SPARC_GX_CMAXY   0xf4
#define SPARC_GX_FG      0x100
#define SPARC_GX_BG      0x104
#define SPARC_GX_ALU     0x108
#define SPARC_GX_PM      0x10c
#define SPARC_GX_PIXM    0x110

#define SPARC_GX_BUSY    0x10000000  // in the status register
#define SPARC_GX_FULL    0x20000000  // in the blit register: ask again

#define SPARC_GX_REG(o)  (sparcgx.fbc[(o) / 4])

static struct
{
    volatile unsigned int *fbc;     // the registers, NULL if not a cgsix
    byte *fb;                       // the screen they draw on
    int w, h;
} sparcgx;

static void SPARC_GXWait(void)
{
    while (SPARC_GX_REG(SPARC_GX_STATUS) & SPARC_GX_BUSY)
    {
    }
}

// Blit with source, 8-bit colour, render, write and show buffer 0;
// copy the source whatever the pattern, colours and masks say.

static void SPARC_GXSetup(void)
{
    SPARC_GXWait();
    SPARC_GX_REG(SPARC_GX_MODE) = 0x0022b280;
    SPARC_GX_REG(SPARC_GX_CLIP) = 0;
    SPARC_GX_REG(SPARC_GX_STATUS) = 0;
    SPARC_GX_REG(SPARC_GX_OFFX) = 0;
    SPARC_GX_REG(SPARC_GX_OFFY) = 0;
    SPARC_GX_REG(SPARC_GX_CMINX) = 0;
    SPARC_GX_REG(SPARC_GX_CMINY) = 0;
    SPARC_GX_REG(SPARC_GX_CMAXX) = sparcgx.w - 1;
    SPARC_GX_REG(SPARC_GX_CMAXY) = sparcgx.h - 1;
    SPARC_GX_REG(SPARC_GX_FG) = 0xff;
    SPARC_GX_REG(SPARC_GX_BG) = 0;
    SPARC_GX_REG(SPARC_GX_PIXM) = ~0U;
    SPARC_GX_REG(SPARC_GX_PM) = ~0U;
    SPARC_GX_REG(SPARC_GX_ALU) = 0xe880cccc;
}

// Copy the w pixels at (x, sy) to (x, dy).  Reading the blit register
// starts it; the answer says whether it was taken.

static void SPARC_GXCopyRow(int x, int sy, int dy, int w)
{
    int r;

    SPARC_GX_REG(SPARC_GX_X0) = x;
    SPARC_GX_REG(SPARC_GX_Y0) = sy;
    SPARC_GX_REG(SPARC_GX_X1) = x + w - 1;
    SPARC_GX_REG(SPARC_GX_Y1) = sy;
    SPARC_GX_REG(SPARC_GX_X2) = x;
    SPARC_GX_REG(SPARC_GX_Y2) = dy;
    SPARC_GX_REG(SPARC_GX_X3) = x + w - 1;
    SPARC_GX_REG(SPARC_GX_Y3) = dy;

    do
    {
        r = (int) SPARC_GX_REG(SPARC_GX_BLIT);
    } while (r < 0 && (r & SPARC_GX_FULL));
}

// The same by the CPU alone, for a machine without SX or a board SX
// can't reach (a cgsix): rows that haven't changed are still left
// alone, and interlace and scan lines still work, but there are no
// hardware effects and no clipping.  Returns false, having drawn
// nothing, if it can't be done this way.

// A store to the framebuffer takes as long whatever its width, so
// rows go eight bytes at a time where they can; memcpy() uses less.

static void SPARC_StoreRow(byte *d, const unsigned int *line, int w)
{
    if ((((unsigned long) d | (unsigned long) w) & 7) == 0)
    {
        uint64_t *o = (uint64_t *) d;
        const uint64_t *s = (const uint64_t *) line;
        int n = w / 8;

        while (n-- > 0)
        {
            *o++ = *s++;
        }
    }
    else
    {
        memcpy(d, line, w);
    }
}

static boolean SPARC_BlitCPU(const sparc_target_t *t, const byte *src,
                            int field)
{
    static unsigned int line[SCREENWIDTH * 4 / 4 + 2]
        __attribute__((aligned(8)));
    int w = SCREENWIDTH * t->xs;
    int pitch = t->pitch;
    byte *dest = t->pic + (size_t) t->py * pitch + t->px;
    boolean full, gx = sparcgx.fbc != NULL && t->pic == sparcgx.fb;
    int y, k;

    if (t->xs < 2 || t->xs > 4 || t->ys < 1 || t->ys > 4
     || t->px < t->vx0 || t->px + w > t->vx1 || t->py < t->vy0
     || t->py + SPARC_RowY(t, SCREENHEIGHT) > t->vy1)
    {
        return false;
    }

    full = sparcdraw.full || !sparcdraw.have_last
        || memcmp(&sparcdraw.last, t, sizeof(*t)) != 0
        || sparcdraw.last_fx != SPARC_FX_NONE;

    if (gx)
    {
        SPARC_GXSetup();
    }

    for (y = 0; y < SCREENHEIGHT; ++y, src += SCREENWIDTH)
    {
        int row = SPARC_RowY(t, y);
        int rh = SPARC_RowY(t, y + 1) - row;
        byte *prev = sparcdraw.prev + y * SCREENWIDTH;
        int parity = -1;
        int first = -1;         // the screen row the CPU has stored

        sparcdraw.row_time[y] = 0;

        if (full || memcmp(src, prev, SCREENWIDTH) != 0)
        {
            memcpy(prev, src, SCREENWIDTH);

            if (field >= 0 && !full)
            {
                parity = field;
                sparcdraw.pending[y] = 1 + !field;
            }
            else
            {
                sparcdraw.pending[y] = 0;
            }
        }
        else if (sparcdraw.pending[y] != 0)
        {
            parity = sparcdraw.pending[y] - 1;
            sparcdraw.pending[y] = 0;
        }
        else
        {
            continue;
        }

        SPARC_ExpandRow(src, line, t->xs, 0, false);

        if (vs.state == 1)
        {
            sparcdraw.row_time[y] = gethrtime();
        }

        for (k = 0; k < rh; ++k)
        {
            byte *d = dest + (size_t) (row + k) * pitch;

            if (SPARC_Lit(t, row + k))
            {
                if (parity >= 0 && ((row + k) & 1) != parity)
                {
                }
                else if (gx && first >= 0)
                {
                    SPARC_GXCopyRow(t->px, t->py + first, t->py + row + k,
                                   w);
                }
                else
                {
                    if (gx)
                    {
                        SPARC_GXWait();
                    }

                    SPARC_StoreRow(d, line, w);
                    first = row + k;
                }
            }
            else if (full)
            {
                if (gx)
                {
                    SPARC_GXWait();
                }

                memset(d, 0, w);
            }
        }
    }

    if (gx)
    {
        SPARC_GXWait();
    }

    sparcdraw.full = false;
    sparcdraw.have_last = true;
    sparcdraw.last = *t;
    sparcdraw.last_fx = SPARC_FX_NONE;

    return true;
}

#endif /* #ifndef I_SPARC_DRAW_H */
