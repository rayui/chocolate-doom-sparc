/* Put the SS20 console back to 1280x1024x76 and give the keyboard back,
   in case Chocolate Doom's console mode was killed without cleaning up. */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/ioccom.h>
#include <sys/cg14io.h>
#include <sys/kbio.h>
#include <sys/kbd.h>
#include <sys/vuid_event.h>
int main(void){
  struct mdi_set_resolution n = { 135000000, 81130, 32, 64, 288, 1280, 384, 76, 2, 8, 32, 1024, 42 };
  struct mdi_cfginfo ci; int fd, v, r;
  fd=open("/dev/fb",O_RDWR); if(fd<0){perror("/dev/fb");} else { ioctl(fd,MDI_SET_PIXELMODE,MDI_8_PIX); if(ioctl(fd,MDI_GET_CFGINFO,&ci)<0||ci.mdi_mode!=8){v=MDI_8_PIX; ioctl(fd,MDI_SET_PIXELMODE,&v);} r=ioctl(fd,MDI_SET_RESOLUTION,&n); ioctl(fd,MDI_GET_CFGINFO,&ci);
    printf("framebuffer: %s, now %dx%d at %d Hz pixel clock\n",r<0?strerror(errno):"ok",ci.mdi_width,ci.mdi_height,ci.mdi_pixfreq); close(fd);}
  fd=open("/dev/kbd",O_RDONLY|O_NONBLOCK); if(fd<0){perror("/dev/kbd");} else { v=TR_ASCII; r=ioctl(fd,KIOCTRANS,&v); v=0; r|=ioctl(fd,KIOCSDIRECT,&v); printf("keyboard: %s\n",r<0?strerror(errno):"ok"); close(fd);}
  fd=open("/dev/mouse",O_RDONLY|O_NONBLOCK); if(fd>=0){ v=VUID_NATIVE; ioctl(fd,VUIDSFORMAT,&v); close(fd);}
  return 0; }
