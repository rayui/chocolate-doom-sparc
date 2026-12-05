/* Test card for cgfourteen hardware blending under a 32-bit X desktop.
   Eight strips, each with a different X look-up entry, in two rows
   (top: right-path alpha 64, bottom: alpha 191).  Left half of each
   strip has random green bytes, right half constant.  Shows for N
   seconds, then puts everything back. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/cg14io.h>

#define RX 160
#define RY 200
#define SW 120
#define NS 8
#define RH 150
#define RW (SW * NS)

static const unsigned char entries[NS] =
    { 0x44, 0x66, 0x56, 0x64, 0x99, 0x65, 0x46, 0x26 };

static int fd, W, H;
static unsigned char *xp, *bp, *gp;
static unsigned char sx[RH * 2][RW], sb[RH * 2][RW], sg[RH * 2][RW];
static unsigned char oxl[NS], oa[256], orr[256], og[256], ob[256];

static void restore(void)
{
    struct mdi_set_xlut xl;
    struct mdi_set_clut cl;
    int y;

    for (y = 0; y < RH * 2; ++y)
    {
        size_t o = (size_t) (RY + y) * W + RX;
        memcpy(xp + o, sx[y], RW);
        memcpy(bp + o, sb[y], RW);
        memcpy(gp + o, sg[y], RW);
    }
    memset(&xl, 0, sizeof(xl)); xl.mask = 0xff; /* bits to write */
    xl.index = 2; xl.count = NS; xl.xbuf = oxl;
    ioctl(fd, MDI_SET_XLUT, &xl);
    cl.lut = MDI_CLUT2; cl.index = 0; cl.count = 256;
    cl.alpha = oa; cl.red = orr; cl.green = og; cl.blue = ob;
    ioctl(fd, MDI_SET_CLUT, &cl);
}

static void bye(int sig) { restore(); _exit(1); }

int main(int argc, char **argv)
{
    struct mdi_cfginfo cfg;
    struct mdi_set_xlut xl;
    struct mdi_set_clut cl;
    unsigned char a[256], v[256], e[NS];
    unsigned int seed = 1;
    size_t len;
    int secs = argc > 1 ? atoi(argv[1]) : 30, x, y, i;

    fd = open("/dev/fb", O_RDWR);
    if (fd < 0 || ioctl(fd, MDI_GET_CFGINFO, &cfg) < 0) { perror("fb"); return 1; }
    if (cfg.mdi_mode != 32) { fprintf(stderr, "not 32-bit mode\n"); return 1; }
    W = cfg.mdi_width; H = cfg.mdi_height; len = (size_t) W * H;
    xp = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, MDI_PLANAR_X32_MAP);
    bp = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, MDI_PLANAR_B32_MAP);
    gp = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, MDI_PLANAR_G32_MAP);
    if (xp == MAP_FAILED || bp == MAP_FAILED || gp == MAP_FAILED) { perror("mmap"); return 1; }

    memset(&xl, 0, sizeof(xl)); xl.mask = 0xff; /* bits to write */
    xl.index = 2; xl.count = NS; xl.xbuf = oxl;
    cl.lut = MDI_CLUT2; cl.index = 0; cl.count = 256;
    cl.alpha = oa; cl.red = orr; cl.green = og; cl.blue = ob;
    if (ioctl(fd, MDI_GET_XLUT, &xl) < 0 || ioctl(fd, MDI_GET_CLUT, &cl) < 0)
    { perror("get tables"); return 1; }

    for (y = 0; y < RH * 2; ++y)
    {
        size_t o = (size_t) (RY + y) * W + RX;
        memcpy(sx[y], xp + o, RW);
        memcpy(sb[y], bp + o, RW);
        memcpy(sg[y], gp + o, RW);
    }

    signal(SIGINT, bye); signal(SIGTERM, bye); signal(SIGHUP, bye);

    /* table 2: mid greys; entries 0-127 alpha 64, 128-255 alpha 191 */
    for (i = 0; i < 256; ++i)
    {
        a[i] = i < 128 ? 64 : 191;
        v[i] = (unsigned char) ((i & 127) * 2);
    }
    cl.alpha = a; cl.red = v; cl.green = v; cl.blue = v;
    if (ioctl(fd, MDI_SET_CLUT, &cl) < 0) { perror("set clut2"); return 1; }

    memcpy(e, entries, NS);
    xl.xbuf = e;
    if (ioctl(fd, MDI_SET_XLUT, &xl) < 0) { perror("set xlut"); restore(); return 1; }

    for (y = 0; y < RH * 2; ++y)
    {
        size_t o = (size_t) (RY + y) * W + RX;
        int hi = y >= RH ? 128 : 0;

        for (x = 0; x < RW; ++x)
        {
            int s = x / SW, sxp = x % SW;

            seed = seed * 1103515245 + 12345;
            bp[o + x] = (unsigned char) (((y % RH) / 10) * 16 + (sxp * 16) / SW);
            gp[o + x] = (unsigned char) (hi + (sxp < SW / 2 ? ((seed >> 16) & 127) : 64));
            xp[o + x] = (unsigned char) (2 + s);
            if (sxp == 0) { bp[o + x] = 4; }
        }
    }

    sleep(secs);
    restore();
    return 0;
}
