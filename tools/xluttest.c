/* Does MDI_SET_XLUT stick?  Set entry 2, read it back by ioctl and
   from the hardware registers, then put it back. */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/cg14io.h>
#include <sys/cg14reg.h>

int main(void)
{
    struct mdi_set_xlut xl;
    unsigned char old, v = 0x44, got = 0;
    unsigned char *reg;
    int fd = open("/dev/fb", O_RDWR), r;

    if (fd < 0) { perror("open"); return 1; }
    memset(&xl, 0, sizeof(xl));
    xl.index = 2; xl.count = 1; xl.xbuf = &old;
    r = ioctl(fd, MDI_GET_XLUT, &xl);
    printf("get: %d, old value %02x\n", r, old);

    reg = mmap(0, 0x10000, PROT_READ, MAP_SHARED, fd, MDI_DIRECT_MAP);
    if (reg == MAP_FAILED) { printf("register map: %s\n", strerror(errno)); reg = 0; }
    else printf("hw xlut[2]=%02x [fa]=%02x [fc]=%02x\n",
                reg[MDI_XLUTOFFSET + 2], reg[MDI_XLUTOFFSET + 0xfa],
                reg[MDI_XLUTOFFSET + 0xfc]);

    xl.xbuf = &v; xl.mask = 0; xl.maskbuf = 0;
    r = ioctl(fd, MDI_SET_XLUT, &xl);
    printf("set mask 0: %d (%s)\n", r, r < 0 ? strerror(errno) : "ok");
    sleep(1);
    xl.xbuf = &got; ioctl(fd, MDI_GET_XLUT, &xl);
    printf("after set (mask 0): ioctl says %02x", got);
    if (reg) printf(", hw %02x", reg[MDI_XLUTOFFSET + 2]);
    printf("\n");

    xl.xbuf = &v; xl.mask = 0xff;
    r = ioctl(fd, MDI_SET_XLUT, &xl);
    sleep(1);
    xl.xbuf = &got; ioctl(fd, MDI_GET_XLUT, &xl);
    printf("after set (mask ff): %d, ioctl says %02x", r, got);
    if (reg) printf(", hw %02x", reg[MDI_XLUTOFFSET + 2]);
    printf("\n");

    xl.xbuf = &old; xl.mask = 0;
    ioctl(fd, MDI_SET_XLUT, &xl);
    xl.mask = 0xff; xl.xbuf = &got; ioctl(fd, MDI_GET_XLUT, &xl);
    if (got != old) { xl.xbuf = &old; ioctl(fd, MDI_SET_XLUT, &xl); }
    xl.xbuf = &got; ioctl(fd, MDI_GET_XLUT, &xl);
    printf("restored: %02x\n", got);
    return 0;
}
