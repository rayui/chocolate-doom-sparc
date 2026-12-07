//
// Test for the SPARC drawing code (src/i_sparc_draw.h) that needs no
// machine: the real code, built with the real cross compiler, is
// run under qemu-sparc against a software model of the SX accelerator
// and a pretend cgfourteen.  After every frame the whole of every plane
// is compared with what should be there, worked out independently.
//
// Built without a C library (there is no Linux libc for this
// compiler), hence the home-made printf and friends.  See run.sh.
//

#include <stddef.h>
#include <stdarg.h>
#include <sys/types.h>
#include <sys/ioccom.h>
#include <sys/cg14io.h>
#include <sys/sxreg.h>

typedef enum { false, true } boolean;
typedef unsigned char byte;
typedef unsigned char Uint8;
typedef struct { Uint8 r, g, b, unused; } SDL_Color;
typedef struct { int width, height; } screen_mode_t;
typedef unsigned long long uint64_t;

#define SCREENWIDTH 320
#define SCREENHEIGHT 200

// ---- a very small C library ----

static long sys3(long n, long a, long b, long c)
{
    register long g1 __asm__("g1") = n;
    register long o0 __asm__("o0") = a;
    register long o1 __asm__("o1") = b;
    register long o2 __asm__("o2") = c;

    __asm__ volatile ("ta 0x10" : "+r"(o0) : "r"(g1), "r"(o1), "r"(o2)
                      : "memory", "cc");
    return o0;
}

void *memcpy(void *d, const void *s, size_t n)
{
    byte *dd = d; const byte *ss = s;
    while (n--) *dd++ = *ss++;
    return d;
}

void *memset(void *d, int c, size_t n)
{
    byte *dd = d;
    while (n--) *dd++ = (byte) c;
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const byte *aa = a, *bb = b;
    for (; n--; ++aa, ++bb) if (*aa != *bb) return *aa - *bb;
    return 0;
}

static int atoi(const char *s)
{
    int v = 0, neg = *s == '-';
    if (neg) ++s;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

static char outbuf[4096];
static int outlen;

static void flush(void)
{
    sys3(4, 1, (long) outbuf, outlen);
    outlen = 0;
}

static void putch(int c)
{
    if (outlen == sizeof(outbuf)) flush();
    outbuf[outlen++] = (char) c;
}

static int tprintf(const char *f, ...)
{
    va_list ap;

    va_start(ap, f);

    for (; *f; ++f)
    {
        if (*f != '%') { putch(*f); continue; }
        ++f;

        if (*f == 's')
        {
            const char *s = va_arg(ap, const char *);
            while (*s) putch(*s++);
        }
        else if (*f == 'd' || *f == 'x')
        {
            char t[16];
            int n = 0, base = *f == 'd' ? 10 : 16;
            int v = va_arg(ap, int);
            unsigned int u = v;

            if (*f == 'd' && v < 0) { putch('-'); u = -v; }
            do { t[n++] = "0123456789abcdef"[u % base]; u /= base; } while (u);
            while (n) putch(t[--n]);
        }
        else putch(*f);
    }

    va_end(ap);
    flush();
    return 0;
}

#define printf tprintf
#define fprintf(f, ...) tprintf(__VA_ARGS__)

static void quit(int code)
{
    flush();
    sys3(1, code, 0, 0);
    for (;;) { }
}

#define CHECK(c) \
    do { if (!(c)) { tprintf("FAILED line %d: %s\n", __LINE__, #c); \
                     quit(1); } } while (0)

// ---- what the game and Solaris would provide ----

hrtime_t gethrtime(void) { return 0; }
static struct { int state; } vs;
static char *no_args[1];
static char **myargv = no_args;
static int myargc = 0;
static int strcmp(const char *a, const char *b)
{
    while (*a != 0 && *a == *b) { ++a; ++b; }
    return (unsigned char) *a - (unsigned char) *b;
}
static int M_CheckParm(char *s) { return 0; }
static int M_CheckParmWithArgs(char *s, int n) { return 0; }
static void SPARC_LoadSettings(void) { }
static void SPARC_SaveSettings(void) { }
static void (*exit_fn)(void);
static int atexit(void (*f)(void)) { exit_fn = f; return 0; }

// A cgfourteen: look-up tables only.

static byte hw_xlut[256], hw_clut[2][4][256];

static int ioctl(int fd, int req, void *arg)
{
    struct mdi_set_xlut *xl = arg;
    struct mdi_set_clut *cl = arg;
    int i, t;

    CHECK(fd == 5);

    switch (req)
    {
        case MDI_GET_XLUT:
            for (i = 0; i < xl->count; ++i)
                xl->xbuf[i] = hw_xlut[xl->index + i];
            return 0;

        case MDI_SET_XLUT:
            for (i = 0; i < xl->count; ++i)
                hw_xlut[xl->index + i] =
                    (hw_xlut[xl->index + i] & ~xl->mask)
                    | (xl->xbuf[i] & xl->mask);
            return 0;

        case MDI_GET_CLUT:
        case MDI_SET_CLUT:
            CHECK(cl->lut == MDI_CLUT1 || cl->lut == MDI_CLUT2);
            t = cl->lut == MDI_CLUT2;

            for (i = 0; i < cl->count; ++i)
            {
                byte *h[4], *u[4];
                int j;

                u[0] = cl->alpha; u[1] = cl->red;
                u[2] = cl->green; u[3] = cl->blue;

                for (j = 0; j < 4; ++j)
                {
                    h[j] = &hw_clut[t][j][cl->index + i];
                    if (req == MDI_GET_CLUT) u[j][i] = *h[j];
                    else *h[j] = u[j][i];
                }
            }
            return 0;
    }

    CHECK(!"unknown ioctl");
    return -1;
}

// ---- the code under test, and a model of SX for it ----

#define SPARC_SX_EMULATE
#define memalign(a, n) NULL
#define open(a, b) (-1)
#define close(a)
#define mmap(a, b, c, d, e, f) NULL
#define munmap(a, b)
#define MAP_FAILED NULL
#define PROT_READ 0
#define PROT_WRITE 0
#define MAP_PRIVATE 0
#define O_RDWR 0
#define SX_PREP_FORSX 0
#define SX_CACHE_CTRL 0
#define SX_REG_MAP 0
typedef struct { int sc_cmd; uint_t sc_orig_vaddr; size_t sc_len; }
    sx_cachectrl_t;

#include "../src/i_sparc_opt.h"
#include "../src/i_sparc_sx.h"
#include "../src/i_sparc_draw.h"

#define FB_W 1280
#define FB_H 1024
#define FB_LEN (FB_W * FB_H)

static byte emu_stage[SPARC_SX_STAGEROW * SPARC_SX_STAGEROWS]
    __attribute__((aligned(4096)));
static byte plane_pic[FB_LEN] __attribute__((aligned(4096)));
static byte plane_x[FB_LEN] __attribute__((aligned(4096)));
static byte plane_g[FB_LEN] __attribute__((aligned(4096)));
static struct sx_register_address emu_regs;
static unsigned int R[128];
static int emu_mem_count;

static byte *SPARC_SXEmuStage(size_t len)
{
    CHECK(len == sizeof(emu_stage));
    return emu_stage;
}

static volatile struct sx_register_address *SPARC_SXEmuRegs(void)
{
    return &emu_regs;
}

static boolean in(byte *p, int n, byte *base, size_t len)
{
    return p >= base && p + n <= base + len;
}

static void SPARC_SXEmuMem(byte *addr, unsigned int insn)
{
    int cnt = ((insn >> 23) & 0x1f) + 1;
    int op = (insn >> 19) & 0xf;
    int type = (insn >> 14) & 0x1f;
    int reg = (insn >> 7) & 0x7f;
    int bytes = type == 0 ? cnt : cnt * 4;
    boolean stage = in(addr, bytes, emu_stage, sizeof(emu_stage));
    int i;

    ++emu_mem_count;

    CHECK((insn >> 28) == 8 && (insn & 0x7f) == 0);
    CHECK(reg >= 8 && reg + cnt <= 128);
    CHECK(type == 0 || type == 0x1b);
    CHECK(stage || in(addr, bytes, plane_pic, FB_LEN)
          || in(addr, bytes, plane_g, FB_LEN));

    if (op == 0xa)
    {
        // Loads come from DRAM: one page per instruction, and longs
        // from a 4-byte boundary.

        CHECK(stage);
        CHECK((addr - emu_stage) / 4096
              == (addr + bytes - 1 - emu_stage) / 4096);
        CHECK(type == 0 || ((unsigned long) addr & 3) == 0);

        for (i = 0; i < cnt; ++i)
        {
            R[reg + i] = type == 0 ? addr[i]
                       : ((unsigned int) addr[i * 4] << 24)
                         | (addr[i * 4 + 1] << 16)
                         | (addr[i * 4 + 2] << 8) | addr[i * 4 + 3];
        }
    }
    else
    {
        CHECK(op == 0 && type == 0x1b && !stage);
        CHECK(((unsigned long) addr & 3) == 0);

        for (i = 0; i < cnt; ++i)
        {
            addr[i * 4] = (byte) (R[reg + i] >> 24);
            addr[i * 4 + 1] = (byte) (R[reg + i] >> 16);
            addr[i * 4 + 2] = (byte) (R[reg + i] >> 8);
            addr[i * 4 + 3] = (byte) R[reg + i];
        }
    }
}

static void SPARC_SXEmuOp(unsigned int insn)
{
    int cnt = ((insn >> 24) & 0xf) + 1;
    int op = (insn >> 21) & 7;
    int sa = (insn >> 14) & 0x7f;
    int d = (insn >> 7) & 0x7f;
    int sb = insn & 0x7f;
    int i;

    CHECK(sa >= 8 && sa + cnt <= 128 && d >= 8 && d + cnt <= 128);

    if ((insn >> 28) == 0xc && op == 5)
    {
        for (i = 0; i < cnt; ++i) R[d + i] = R[sa + i] << sb;
    }
    else if ((insn >> 28) == 0xb && op == 6)
    {
        CHECK(sb >= 8 && sb + cnt <= 128);
        for (i = 0; i < cnt; ++i) R[d + i] = R[sa + i] | R[sb + i];
    }
    else
    {
        CHECK(!"unknown SX instruction");
    }
}

// ---- the tests ----

#define GUARD_PIC 0xee
#define GUARD_G 0x77

static byte frame[SCREENWIDTH * SCREENHEIGHT];
static unsigned int seed = 1;
static byte plain_x;
static int checks;
static boolean green_free;

static unsigned int rnd(void)
{
    seed = seed * 1103515245 + 12345;
    return seed >> 16;
}

static void new_rows(int howmany)
{
    int i, x;

    for (i = 0; i < howmany; ++i)
    {
        int y = howmany == SCREENHEIGHT ? i : rnd() % SCREENHEIGHT;

        for (x = 0; x < SCREENWIDTH; ++x)
        {
            // Not the guard values, and never 1 off a neighbour by
            // accident too often.
            frame[y * SCREENWIDTH + x] = (byte) (rnd() % 200);
        }
    }
}

// Where game rows go on the screen, worked out the slow way: row y
// starts at screen row ys * y, or for a tall picture 1.2 * ys * y,
// rounded down.

static int row_top(const sparc_target_t *t, int y)
{
    return t->tall ? (y * t->ys * 12) / 10 : y * t->ys;
}

static int pic_height(const sparc_target_t *t)
{
    return row_top(t, SCREENHEIGHT);
}

// The game row that screen row Y of the picture belongs to; *k is how
// far down that row it is, and *rh the row's height.

static int game_row(const sparc_target_t *t, int Y, int *k, int *rh)
{
    int y = 0;

    while (y + 1 < SCREENHEIGHT && row_top(t, y + 1) <= Y)
    {
        ++y;
    }

    if (k != NULL)
    {
        *k = Y - row_top(t, y);
    }

    if (rh != NULL)
    {
        *rh = row_top(t, y + 1) - row_top(t, y);
    }

    return y;
}

// What the picture plane should show at (X, Y) of the picture.

static boolean test_vert;       // smoothing up and down only

// (comb: the comb's sideways copy, A A n n.)

static byte want_pic(const sparc_target_t *t, boolean comb, int X, int Y)
{
    int x = X / t->xs, y = game_row(t, Y, NULL, NULL);

    if (comb && X % 4 >= 2 && x < SCREENWIDTH - 1)
    {
        x += 1;
    }

    return frame[y * SCREENWIDTH + x];
}

static void check_screen(const sparc_target_t *t, int fx, int comb,
                         const char *what)
{
    int w = SCREENWIDTH * t->xs, h = pic_height(t);
    int sx, sy;

    for (sy = 0; sy < FB_H; ++sy)
    {
        int gk = 0, grh = 1;
        int gy = sy - t->py >= 0 && sy - t->py < h
               ? game_row(t, sy - t->py, &gk, &grh) : 0;

        for (sx = 0; sx < FB_W; ++sx)
        {
            int X = sx - t->px, Y = sy - t->py;
            size_t o = (size_t) sy * FB_W + sx;
            boolean inpic = X >= 0 && X < w && Y >= 0 && Y < h
                         && sy < t->lines;
            boolean vis = inpic && sx >= t->vx0 && sx < t->vx1
                       && sy >= t->vy0 && sy < t->vy1;
            byte p = vis ? want_pic(t, false, X, Y) : GUARD_PIC;
            boolean blend = inpic
                && fx == SPARC_FX_SMOOTH
                && (comb == 2 ? gy >= 1 && gk < grh / 2
                    : comb ? gy >= 1 || gk >= grh / 2 : Y >= 1);

            if (plane_pic[o] != p)
            {
                tprintf("FAILED %s: picture at screen %d,%d is %x, "
                        "should be %x\n", what, sx, sy, plane_pic[o], p);
                quit(1);
            }

            if (plane_x[o] != (blend ? 1 : plain_x))
            {
                tprintf("FAILED %s: X byte at screen %d,%d is %x\n",
                        what, sx, sy, plane_x[o]);
                quit(1);
            }

            // After the effect is switched off the green plane under
            // the picture holds what was left behind, which is fine:
            // nothing looks at it unmarked.

            if (green_free && inpic)
            {
                continue;
            }

            if (blend)
            {
                p = !comb ? want_pic(t, false, X > 0 ? X - 1 : 0, Y - 1)
                  : gk < grh / 2 ? want_pic(t, false, X, row_top(t, gy - 1))
                  : want_pic(t, true, X, Y);
            }
            else
            {
                p = GUARD_G;
            }

            if (plane_g[o] != p)
            {
                tprintf("FAILED %s: second copy at screen %d,%d is %x, "
                        "should be %x\n", what, sx, sy, plane_g[o], p);
                quit(1);
            }
        }
    }

    ++checks;
}

// One arrangement: draw a run of frames and check the screen after
// each.  planes: whether the board is in 32-bit mode.

static void run(const char *what, sparc_target_t t, int want_fx,
                boolean planes)
{
    int w = SCREENWIDTH * t.xs, h = pic_height(&t);
    boolean clipped = t.px < t.vx0 || t.px + w > t.vx1 || t.py < t.vy0
                   || t.py + h > t.vy1;
    int fx = planes && !clipped ? want_fx : SPARC_FX_NONE;
    int comb = want_fx != SPARC_FX_SMOOTH || t.xs != 4 || t.ys < 2 ? 0
             : test_vert ? 2 : 1;
    byte old_xlut[256], old_clut[4][256];
    int i, before;

    // A fresh screen, and nothing remembered from the last run.

    SPARC_FxShutdown();
    memset(&sparcfx, 0, sizeof(sparcfx));
    memset(&sparcdraw, 0, sizeof(sparcdraw));
    memset(&sparcopt, 0, sizeof(sparcopt));
    sparcopt.parsed = true;
    sparcopt.fx = want_fx;
    sparcopt.vert = test_vert;

    green_free = false;
    plain_x = t.own_tables ? 0 : 0xfa;
    memset(plane_pic, GUARD_PIC, FB_LEN);
    memset(plane_g, GUARD_G, FB_LEN);
    memset(plane_x, plain_x, FB_LEN);

    for (i = 0; i < 256; ++i)
    {
        hw_xlut[i] = (byte) (0x80 + i % 3);
        hw_clut[1][0][i] = (byte) i;
        hw_clut[1][1][i] = (byte) (255 - i);
        hw_clut[0][1][i] = (byte) (i / 2);
        hw_clut[0][2][i] = (byte) (i / 3);
        hw_clut[0][3][i] = (byte) (i / 4);
    }

    memcpy(old_xlut, hw_xlut, 256);
    memcpy(old_clut, hw_clut[1], sizeof(old_clut));

    t.fd = 5;
    t.pic = plane_pic;
    t.xpl = planes ? plane_x : NULL;
    t.gpl = planes ? plane_g : NULL;
    t.pitch = FB_W;

    if (t.own_tables)
    {
        SPARC_FxPalette(hw_clut[0][1], hw_clut[0][2], hw_clut[0][3]);
    }

    // Everything new; a few rows new; nothing new.

    new_rows(SCREENHEIGHT);
    CHECK(SPARC_Blit(&t, frame, -1));
    check_screen(&t, fx, comb, what);

    new_rows(12);
    CHECK(SPARC_Blit(&t, frame, -1));
    check_screen(&t, fx, comb, what);

    before = emu_mem_count;
    CHECK(SPARC_Blit(&t, frame, -1));
    check_screen(&t, fx, comb, what);
    CHECK(emu_mem_count == before);     // an unchanged frame costs nothing

    // Interlaced: each field alone leaves the screen half done, the
    // two together must leave it right.

    new_rows(SCREENHEIGHT);
    CHECK(SPARC_Blit(&t, frame, 0));
    CHECK(SPARC_Blit(&t, frame, 1));
    check_screen(&t, fx, comb, what);

    new_rows(30);
    CHECK(SPARC_Blit(&t, frame, 1));
    new_rows(0);
    CHECK(SPARC_Blit(&t, frame, 0));
    check_screen(&t, fx, comb, what);

    // The tables: set up as documented while running...

    if (fx != SPARC_FX_NONE)
    {
        CHECK(hw_xlut[1] == 0x66);
        CHECK(hw_xlut[0] == (t.own_tables ? 0x44 : old_xlut[0]));
        CHECK(hw_xlut[2] == old_xlut[2]);

        for (i = 0; i < 256; ++i)
        {
            CHECK(hw_clut[1][0][i] == 64);
            CHECK(hw_clut[1][1][i] == hw_clut[0][1][i]);
            CHECK(hw_clut[1][2][i] == hw_clut[0][2][i]);
            CHECK(hw_clut[1][3][i] == hw_clut[0][3][i]);
        }
    }

    // ... and everything put back afterwards.

    SPARC_FxShutdown();
    CHECK(memcmp(old_xlut, hw_xlut, 256) == 0);
    CHECK(memcmp(old_clut, hw_clut[1], sizeof(old_clut)) == 0);
    green_free = true;
    check_screen(&t, SPARC_FX_NONE, comb, what);

    tprintf("ok  %s\n", what);
}

// The same picture drawn by the CPU alone, as on a machine without SX.

static void run_cpu(const char *what, sparc_target_t t)
{
    int before;

    SPARC_FxShutdown();
    memset(&sparcfx, 0, sizeof(sparcfx));
    memset(&sparcdraw, 0, sizeof(sparcdraw));
    memset(&sparcopt, 0, sizeof(sparcopt));
    sparcopt.parsed = true;

    green_free = false;
    plain_x = 0xfa;
    memset(plane_pic, GUARD_PIC, FB_LEN);
    memset(plane_g, GUARD_G, FB_LEN);
    memset(plane_x, plain_x, FB_LEN);

    t.fd = -1;
    t.pic = plane_pic;
    t.xpl = NULL;
    t.gpl = NULL;
    t.pitch = FB_W;

    new_rows(SCREENHEIGHT);
    CHECK(SPARC_BlitCPU(&t, frame, -1));
    check_screen(&t, SPARC_FX_NONE, false, what);

    new_rows(12);
    CHECK(SPARC_BlitCPU(&t, frame, -1));
    check_screen(&t, SPARC_FX_NONE, false, what);

    // An unchanged frame must write nothing: spoil the screen and see
    // that it stays spoilt, then force a redraw.

    before = plane_pic[(size_t) t.py * FB_W + t.px];
    plane_pic[(size_t) t.py * FB_W + t.px] = (byte) (before ^ 0x55);
    CHECK(SPARC_BlitCPU(&t, frame, -1));
    CHECK(plane_pic[(size_t) t.py * FB_W + t.px] == (byte) (before ^ 0x55));
    SPARC_Invalidate();
    CHECK(SPARC_BlitCPU(&t, frame, -1));
    check_screen(&t, SPARC_FX_NONE, false, what);

    new_rows(SCREENHEIGHT);
    CHECK(SPARC_BlitCPU(&t, frame, 0));
    CHECK(SPARC_BlitCPU(&t, frame, 1));
    check_screen(&t, SPARC_FX_NONE, false, what);

    new_rows(30);
    CHECK(SPARC_BlitCPU(&t, frame, 1));
    new_rows(0);
    CHECK(SPARC_BlitCPU(&t, frame, 0));
    check_screen(&t, SPARC_FX_NONE, false, what);

    green_free = true;
    tprintf("ok  %s\n", what);
}

// Terminal mode: only the upper half of each game row's screen rows is
// lit, the rest are black, and with a field given only the even or the
// odd game rows are brought up to date.

static byte shown[SCREENWIDTH * SCREENHEIGHT];

static void check_terminal(const sparc_target_t *t, const char *what)
{
    int w = SCREENWIDTH * t->xs, h = pic_height(t);
    int sx, sy;

    ++checks;

    for (sy = 0; sy < FB_H; ++sy)
    {
        int gk = 0, grh = 1;
        int gy = sy - t->py >= 0 && sy - t->py < h
               ? game_row(t, sy - t->py, &gk, &grh) : 0;
        // Scan lines are evenly spaced down the picture.

        boolean dark = (sy - t->py) % t->ys >= (t->ys + 1) / 2;
        for (sx = 0; sx < FB_W; ++sx)
        {
            int X = sx - t->px, Y = sy - t->py;
            size_t o = (size_t) sy * FB_W + sx;
            boolean vis = X >= 0 && X < w && Y >= 0 && Y < h
                       && sx >= t->vx0 && sx < t->vx1
                       && sy >= t->vy0 && sy < t->vy1;
            byte p = !vis ? GUARD_PIC : dark ? 0
                   : shown[gy * SCREENWIDTH + X / t->xs];

            if (plane_pic[o] != p)
            {
                tprintf("FAILED %s: picture at screen %d,%d is %x, "
                        "should be %x\n", what, sx, sy, plane_pic[o], p);
                quit(1);
            }

            if (plane_x[o] != plain_x || plane_g[o] != GUARD_G)
            {
                tprintf("FAILED %s: other planes touched at %d,%d\n",
                        what, sx, sy);
                quit(1);
            }
        }
    }
}

static void show_rows(int field)
{
    int y;

    for (y = 0; y < SCREENHEIGHT; ++y)
    {
        if (field < 0 || (y & 1) == field)
        {
            memcpy(shown + y * SCREENWIDTH, frame + y * SCREENWIDTH,
                   SCREENWIDTH);
        }
    }
}

static void run_terminal(const char *what, sparc_target_t t)
{
    int before;

    SPARC_FxShutdown();
    memset(&sparcfx, 0, sizeof(sparcfx));
    memset(&sparcdraw, 0, sizeof(sparcdraw));
    memset(&sparcopt, 0, sizeof(sparcopt));
    sparcopt.parsed = true;
    sparcopt.terminal = true;
    sparcopt.scan = true;
    sparcopt.interlace = false;
    sparcopt.fx = SPARC_FX_NONE;

    plain_x = t.own_tables ? 0 : 0xfa;
    memset(plane_pic, GUARD_PIC, FB_LEN);
    memset(plane_g, GUARD_G, FB_LEN);
    memset(plane_x, plain_x, FB_LEN);

    t.fd = 5;
    t.pic = plane_pic;
    t.xpl = plane_x;
    t.gpl = plane_g;
    t.pitch = FB_W;

    // The first frame is drawn whole.

    new_rows(SCREENHEIGHT);
    CHECK(SPARC_Blit(&t, frame, -1));
    show_rows(-1);
    check_terminal(&t, what);

    // Then again, twice, with every row changed.

    new_rows(SCREENHEIGHT);
    CHECK(SPARC_Blit(&t, frame, -1));
    show_rows(-1);
    check_terminal(&t, what);
    CHECK(SPARC_Blit(&t, frame, -1));
    show_rows(-1);
    check_terminal(&t, what);

    new_rows(25);
    CHECK(SPARC_Blit(&t, frame, -1));
    show_rows(-1);
    check_terminal(&t, what);
    CHECK(SPARC_Blit(&t, frame, -1));
    show_rows(-1);
    check_terminal(&t, what);

    before = emu_mem_count;
    CHECK(SPARC_Blit(&t, frame, -1));
    CHECK(SPARC_Blit(&t, frame, -1));
    check_terminal(&t, what);
    CHECK(emu_mem_count == before);

    SPARC_FxShutdown();
    sparcopt.terminal = false;
    sparcopt.scan = false;
    tprintf("ok  %s\n", what);
}

static sparc_target_t target(int xs, int ys, int px, int py, int lines,
                            boolean own)
{
    sparc_target_t t;

    memset(&t, 0, sizeof(t));
    t.xs = xs;
    t.ys = ys;
    t.px = px;
    t.py = py;
    t.lines = lines;
    t.vx1 = FB_W;
    t.vy1 = lines;
    t.own_tables = own;

    return t;
}

// The same, a fifth taller.

static sparc_target_t tall(sparc_target_t t)
{
    t.tall = true;
    return t;
}

void start(void) __asm__("_start");

void start(void)
{
    static const char *fxname[2] = { "plain", "smooth" };
    static char name[64];
    sparc_target_t t;
    int fx, scale, px, i;

    // The console: 1280x400, 4 across and 2 down, 8-bit or 32-bit.

    for (fx = 0; fx < 2; ++fx)
    {
        for (i = 0; i < 2; ++i)
        {
            char *n = name;
            const char *a = "console, ", *b = fxname[fx];
            const char *c = i ? ", 32-bit" : ", 8-bit";

            while (*a) *n++ = *a++;
            while (*b) *n++ = *b++;
            while (*c) *n++ = *c++;
            *n = 0;

            run(name, target(4, 2, 0, 0, 400, true), fx, i);
        }
    }

    // Windows under X: every size, at every alignment.

    for (fx = 0; fx < 2; ++fx)
    {
        for (scale = 2; scale <= 4; ++scale)
        {
            for (px = 0; px < (scale == 4 ? 1 : 9); ++px)
            {
                char *n = name;
                const char *a = "window ", *b = fxname[fx];

                while (*a) *n++ = *a++;
                *n++ = (char) ('0' + scale);
                *n++ = 'x';
                *n++ = ' ';
                *n++ = '+';
                *n++ = (char) ('0' + px);
                *n++ = ' ';
                while (*b) *n++ = *b++;
                *n = 0;

                run(name, target(scale, scale, px, 61 + px, FB_H, false),
                    fx, true);
            }
        }
    }

    // Full screen under X: 4 across, 4 down, between black bars.

    for (fx = 0; fx < 2; ++fx)
    {
        run(fx == 0 ? "full screen, plain" : "full screen, smooth",
            target(4, 4, 0, 112, FB_H, false),
            fx, true);
    }

    // Tall pictures (320x240 enlarged): the console's 480 lines, windows
    // and the full screen.

    for (fx = 0; fx < 2; ++fx)
    {
        for (i = 0; i < 2; ++i)
        {
            run(fx == 0 ? "tall console, plain" : "tall console, smooth",
                tall(target(4, 2, 0, 0, 480, true)), fx, i);
        }

        for (scale = 2; scale <= 4; ++scale)
        {
            for (px = 0; px < 6; px += 5)
            {
                run(fx == 0 ? "tall window, plain" : "tall window, smooth",
                    tall(target(scale, scale, px, 32 + px, FB_H, false)),
                    fx, true);
            }
        }
    }

    t = tall(target(3, 3, 7, 5, FB_H, false));
    t.vx0 = 40;
    t.vy0 = 37;
    t.vx1 = 900;
    t.vy1 = 600;
    run("tall window 3x, cut off all round", t, SPARC_FX_NONE, true);

    // No SX at all (or a cgsix): the CPU draws.

    run_cpu("CPU, window 2x", target(2, 2, 33, 70, FB_H, false));
    run_cpu("CPU, window 3x", target(3, 3, 5, 3, FB_H, false));
    run_cpu("CPU, window 4x", target(4, 4, 0, 100, FB_H, false));
    run_cpu("CPU, tall window 2x", tall(target(2, 2, 41, 9, FB_H, false)));
    run_cpu("CPU, tall window 3x", tall(target(3, 3, 8, 16, FB_H, false)));
    run_cpu("CPU, console", target(4, 2, 0, 0, 400, true));
    run_cpu("CPU, console 480", tall(target(4, 2, 0, 0, 480, true)));

    t = target(3, 3, 7, 5, FB_H, false);
    t.vx0 = 40;
    CHECK(!SPARC_BlitCPU(&t, frame, -1));    // it doesn't clip

    // An X server in 8-bit mode: no planes to blend.

    run("window 2x, 8-bit X, smooth asked for",
        target(2, 2, 33, 70, FB_H, false), SPARC_FX_SMOOTH, false);

    // Windows cut off at each edge, and at all of them.

    for (fx = 0; fx < 2; ++fx)
    {
        t = target(4, 4, 0, 100, FB_H, false);
        t.vx0 = 6;
        t.vx1 = FB_W - 6;
        run(fx ? "window 4x, sides cut off, smooth asked for"
               : "window 4x, sides cut off", t, fx, true);

        t = target(3, 3, 501, 700, FB_H, false);
        run(fx ? "window 3x, off the bottom and right, smooth asked for"
               : "window 3x, off the bottom and right", t, fx, true);

        t = target(2, 2, 100, 100, FB_H, false);
        t.vx0 = 131;
        t.vy0 = 177;
        t.vx1 = 600;
        t.vy1 = 421;
        run(fx ? "window 2x, cut off all round, smooth asked for"
               : "window 2x, cut off all round", t, fx, true);
    }

    // The console's shape somewhere it doesn't fit, so that the CPU
    // has to do the comb.

    run("4 across 2 down, off the right, smooth asked for",
        target(4, 2, 3, 41, 480, true), SPARC_FX_SMOOTH, true);

    t = target(4, 2, 0, 40, 480, true);
    t.vx0 = 5;
    run("4 across 2 down, left cut off, smooth asked for", t,
        SPARC_FX_SMOOTH, true);

    // More of the comb: SX widening the rows, the CPU doing it (a
    // window not on a 4-byte boundary), and tall pixels.

    run("console, smooth", target(4, 2, 0, 0, 400, true),
        SPARC_FX_SMOOTH, true);
    run("full screen, smooth", target(4, 4, 0, 112, FB_H, false),
        SPARC_FX_SMOOTH, true);
    run("tall console, smooth", tall(target(4, 2, 0, 0, 480, true)),
        SPARC_FX_SMOOTH, true);

    for (px = 1; px < 4; ++px)
    {
        run("window 4x, smooth", target(4, 4, px, 100, FB_H, false),
            SPARC_FX_SMOOTH, true);
        run("tall window 4x, smooth",
            tall(target(4, 4, px, 32, FB_H, false)), SPARC_FX_SMOOTH, true);
    }

    // Smoothing up and down only: the same shapes, and one where it
    // makes no difference.

    test_vert = true;
    run("console, vsmooth", target(4, 2, 0, 0, 400, true),
        SPARC_FX_SMOOTH, true);
    run("full screen, vsmooth", target(4, 4, 0, 112, FB_H, false),
        SPARC_FX_SMOOTH, true);
    run("tall console, vsmooth", tall(target(4, 2, 0, 0, 480, true)),
        SPARC_FX_SMOOTH, true);

    for (px = 1; px < 4; ++px)
    {
        run("window 4x, vsmooth", target(4, 4, px, 100, FB_H, false),
            SPARC_FX_SMOOTH, true);
        run("tall window 4x, vsmooth",
            tall(target(4, 4, px, 32, FB_H, false)), SPARC_FX_SMOOTH, true);
    }

    run("window 2x, vsmooth asked for",
        target(2, 2, 8, 16, FB_H, false), SPARC_FX_SMOOTH, true);
    test_vert = false;

    // Terminal mode: console, windows of each size (aligned and not),
    // full screen, and cut off.

    run_terminal("terminal, console", target(4, 2, 0, 0, 400, true));
    run_terminal("terminal, window 2x", target(2, 2, 64, 61, FB_H, false));
    run_terminal("terminal, window 2x +3", target(2, 2, 67, 61, FB_H, false));
    run_terminal("terminal, window 3x +5", target(3, 3, 5, 77, FB_H, false));
    run_terminal("terminal, full screen", target(4, 4, 0, 112, FB_H, false));

    t = target(2, 2, 100, 100, FB_H, false);
    t.vx0 = 131;
    t.vy0 = 177;
    t.vx1 = 600;
    t.vy1 = 421;
    run_terminal("terminal, window 2x, cut off all round", t);

    run_terminal("terminal, tall console",
                 tall(target(4, 2, 0, 0, 480, true)));
    run_terminal("terminal, tall window 3x +5",
                 tall(target(3, 3, 5, 32, FB_H, false)));

    tprintf("all passed: %d screens checked\n", checks);
    quit(0);
}
