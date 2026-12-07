/* Put a cgfourteen console back to 1280x1024x76, and it or a cgsix
   back to its usual colours (white paper, black ink) and a clear screen, and give the keyboard
   back, in case Chocolate Doom's console mode was killed without
   cleaning up. */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/ioccom.h>
#include <sys/cg14io.h>
#include <sys/fbio.h>
#include <sys/cg6reg.h>
#include <sys/kbio.h>
#include <sys/kbd.h>
#include <sys/vuid_event.h>
int main(void){
  struct mdi_set_resolution n = { 135000000, 81130, 32, 64, 288, 1280, 384, 76, 2, 8, 32, 1024, 42 };
  struct mdi_cfginfo ci; int fd, v, r;
  struct fbgattr ga;
  fd=open("/dev/fb",O_RDWR); if(fd<0){perror("/dev/fb");}
  else if(ioctl(fd,MDI_GET_CFGINFO,&ci)<0 && ioctl(fd,FBIOGATTR,&ga)==0 && ga.real_type==FBTYPE_SUNFAST_COLOR){
    /* A cgsix: only the colours and the screen to put right. */
    static unsigned char c[256]; struct fbcmap cm; size_t len=(size_t)ga.fbtype.fb_width*ga.fbtype.fb_height; void *p;
    c[0]=255; cm.index=0; cm.count=256; cm.red=c; cm.green=c; cm.blue=c; r=ioctl(fd,FBIOPUTCMAP,&cm);
    p=mmap(0,len,PROT_READ|PROT_WRITE,MAP_SHARED,fd,CG6_VADDR_COLOR);
    if(p!=MAP_FAILED){ memset(p,0,len); munmap(p,len); }
    printf("cgsix colours and screen: %s\n",r<0||p==MAP_FAILED?strerror(errno):"ok"); close(fd); }
  else { ioctl(fd,MDI_SET_PIXELMODE,MDI_8_PIX); if(ioctl(fd,MDI_GET_CFGINFO,&ci)<0||ci.mdi_mode!=8){v=MDI_8_PIX; ioctl(fd,MDI_SET_PIXELMODE,&v);} r=ioctl(fd,MDI_SET_RESOLUTION,&n); ioctl(fd,MDI_GET_CFGINFO,&ci);
    printf("framebuffer: %s, now %dx%d at %d Hz pixel clock\n",r<0?strerror(errno):"ok",ci.mdi_width,ci.mdi_height,ci.mdi_pixfreq);
    { static unsigned char a[256], c[256]; struct mdi_set_clut k; int luts[2] = { MDI_CLUT1, MDI_CLUT2 }; int i; void *p;
      c[0]=255;
      for(i=0;i<2;++i){ k.lut=luts[i]; k.index=0; k.count=256; k.alpha=a; k.red=c; k.green=c; k.blue=c; r=ioctl(fd,MDI_SET_CLUT,&k); }
      p=mmap(0,1280*1024,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
      if(p!=MAP_FAILED){ memset(p,0,1280*1024); munmap(p,1280*1024); }
      printf("colours and screen: %s\n",r<0||p==MAP_FAILED?strerror(errno):"ok"); }
    close(fd);}
  fd=open("/dev/kbd",O_RDONLY|O_NONBLOCK); if(fd<0){perror("/dev/kbd");} else { v=TR_ASCII; r=ioctl(fd,KIOCTRANS,&v); v=0; r|=ioctl(fd,KIOCSDIRECT,&v); printf("keyboard: %s\n",r<0?strerror(errno):"ok"); close(fd);}
  fd=open("/dev/mouse",O_RDONLY|O_NONBLOCK); if(fd>=0){ v=VUID_NATIVE; ioctl(fd,VUIDSFORMAT,&v); close(fd);}
  return 0; }
