/* Host-side test of the actual console loop with a simulated framebuffer. */
#include <errno.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <arpa/inet.h>
typedef uint32_t u32;
typedef uint16_t u16;
struct fb_info {
    struct { unsigned int bits_per_pixel,xres,yres,yoffset;
        struct { unsigned int offset; } red,blue; } var;
    struct { unsigned int line_length; } fix;
    unsigned int screen_size, state;
    unsigned char *screen_base;
};
static unsigned int frame,txcount,ct07_lcm_spi_epoch;
static u32 ram[960][256];
static struct fb_info fb;
#define __iomem
#define kzalloc(size,flags) calloc(1,size)
#define kfree free
#define pr_warn(...)
#define pr_err(...)
#define pr_warn_ratelimited(...)
#define pr_warn_once(...)
#define FBINFO_STATE_RUNNING 0
#define ACCESS_ONCE(x) (x)
#define cpu_to_be16 htons
#define readl_relaxed(p) (*(p))
#define ct07_lcm_ready() (frame>1)
#define kthread_should_stop() (frame>=8)
static void msleep(int ms) {
    assert(ms==100);
    switch (++frame) {
    case 3: ram[0][240]=0xffffff; break; /* padded columns must be ignored */
    case 4: fb.var.yoffset=320; break;
    case 5: ct07_lcm_spi_epoch++; break;
    case 6: fb.var.yoffset=641; break; /* reject out of bounds */
    case 7: fb.var.yoffset=640; break;
    }
}
static int ct07_lcm_spi_send_rows(unsigned char *buf,int y,int rows,int width,bool all) {
    assert(y==0 && rows==320 && width==240 && all);
    assert(frame==2 || frame==4 || frame==5 || frame==7);
    if(frame==2) {
        assert(buf[0]==0xf8 && buf[1]==0);
        assert(buf[2]==7 && buf[3]==0xe0);
        assert(buf[4]==0 && buf[5]==0x1f);
        assert(buf[480]==255 && buf[481]==255);
    } else if(frame==7) assert(buf[153598]==0xf8 && buf[153599]==0x1f);
    else assert(buf[0]==0 && buf[1]==0);
    txcount++;
    return 0;
}
#include "direct.c"
int main(void) {
    fb.screen_base=(unsigned char *)ram;
    fb.screen_size=sizeof ram;
    fb.fix.line_length=1024;
    fb.var.bits_per_pixel=32;
    fb.var.xres=240; fb.var.yres=320; fb.var.blue.offset=16;
    ram[0][0]=255; ram[0][1]=0xff00; ram[0][2]=0xff0000;
    ram[1][0]=0xffffff; ram[959][239]=0xff00ff;
    assert(ct07_console_loop(&fb)==0 && txcount==4);
    puts("RGB565, padding, pan, reset, bounds and unchanged frames OK");
}
