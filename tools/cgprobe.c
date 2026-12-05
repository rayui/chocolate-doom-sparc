/* Read-only look at how the X server has set up the cgfourteen:
   X look-up table, colour tables, and what is in the X plane. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/cg14io.h>

int main(void)
{
    struct mdi_cfginfo cfg;
    struct mdi_set_xlut xl;
    struct mdi_set_clut cl;
    unsigned char x[256], a[256], r[256], g[256], b[256];
    unsigned char *xp, *gp, *rp;
    long hist[256], gh = 0, rh = 0;
    size_t len;
    int fd = open("/dev/fb", O_RDONLY), i, lut;

    if (fd < 0) { perror("/dev/fb"); return 1; }
    if (ioctl(fd, MDI_GET_CFGINFO, &cfg) < 0) { perror("cfginfo"); return 1; }
    printf("mode %d, %dx%d, ncluts %d, size %d\n", cfg.mdi_mode,
           cfg.mdi_width, cfg.mdi_height, cfg.mdi_ncluts, cfg.mdi_size);

    memset(&xl, 0, sizeof(xl));
    xl.index = 0; xl.count = 256; xl.xbuf = x;
    if (ioctl(fd, MDI_GET_XLUT, &xl) < 0) perror("get xlut");
    else
    {
        printf("xlut:");
        for (i = 0; i < 256; ++i)
        {
            if (i % 16 == 0) printf("\n %02x:", i);
            printf(" %02x", x[i]);
        }
        printf("\n");
    }

    for (lut = 1; lut <= 3; ++lut)
    {
        int lutid = lut == 1 ? MDI_CLUT1 : lut == 2 ? MDI_CLUT2 : MDI_CLUT3;
        int na = 0;

        cl.lut = lutid; cl.index = 0; cl.count = 256;
        cl.alpha = a; cl.red = r; cl.green = g; cl.blue = b;
        if (ioctl(fd, MDI_GET_CLUT, &cl) < 0) { perror("get clut"); continue; }
        for (i = 0; i < 256; ++i) if (a[i]) ++na;
        printf("clut%d: %d entries with alpha != 0; first 6:", lut, na);
        for (i = 0; i < 6; ++i)
            printf(" (a%02x %02x%02x%02x)", a[i], r[i], g[i], b[i]);
        printf("\n");
    }

    len = (size_t) cfg.mdi_width * cfg.mdi_height;
    xp = mmap(0, len, PROT_READ, MAP_SHARED, fd, MDI_PLANAR_X32_MAP);
    gp = mmap(0, len, PROT_READ, MAP_SHARED, fd, MDI_PLANAR_G32_MAP);
    rp = mmap(0, len, PROT_READ, MAP_SHARED, fd, MDI_PLANAR_R32_MAP);
    if (xp == MAP_FAILED || gp == MAP_FAILED || rp == MAP_FAILED)
    { perror("mmap"); return 1; }

    memset(hist, 0, sizeof(hist));
    for (i = 0; i < (int) len; ++i)
    {
        ++hist[xp[i]];
        if (gp[i]) ++gh;
        if (rp[i]) ++rh;
    }
    printf("X plane values on screen:");
    for (i = 0; i < 256; ++i) if (hist[i]) printf(" %02x:%ld", i, hist[i]);
    printf("\nnon-zero bytes: green plane %ld, red plane %ld of %ld\n",
           gh, rh, (long) len);
    return 0;
}
