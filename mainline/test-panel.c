#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
#include <arpa/inet.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint16_t __be16;
struct gpio_desc { bool value; };
struct spi_device { int phase; };
struct delayed_work { int dummy; };
struct fb_info { char *screen_buffer; };
#define READ_ONCE(x) (x)
#define cpu_to_be16 htons
static struct gpio_desc cs, dc;
static int row, broken;
static void gpiod_set_value_cansleep(struct gpio_desc *d, int val) { d->value = val; }
static int spi_write(struct spi_device *s, const void *buf, size_t len)
{
    const u8 *b = buf;
    assert(cs.value);
    assert(dc.value == (s->phase % 2));
    switch(s->phase++) {
    case 0: assert(len == 1 && *b == 0x2a); break;
    case 1: assert(len == 4 && !memcmp(b,(u8[]){0,0,0,239},4)); break;
    case 2: assert(len == 1 && *b == 0x2b); break;
    case 3: assert(len == 4 && b[0]*256+b[1]==row && b[2]*256+b[3]==row+31); break;
    case 4: assert(len == 1 && *b == 0x2c); break;
    case 5:
        assert(len==15360 && len%1024==0);
        if (!row) assert(!memcmp(b,(u8[]){248,0,7,224,0,31},6));
        return broken ? -1 : 0;
    default: assert(0);
    }
    return 0;
}
#include "lcd-test.inc"
int main(void)
{
    static u32 screen[320][256];
    static u16 old[320*240], block[32*240];
    u8 cmd[8];
    struct spi_device s = {};
    struct fb_info fb = {(char *)screen};
    struct ct07_lcd lcd = {.spi=&s,.cs=&cs,.dc=&dc,.block=block,.sent=old,.info=&fb,.initial=true,.cmd=cmd};
    screen[0][0]=0xff0000;
    screen[0][1]=0x00ff00;
    screen[0][2]=0x0000ff;
    for (row=0; row<320; row+=32) {
        s.phase=0;
        assert(!ct07_update(&lcd,row) && s.phase==6 && !cs.value);
    }
    lcd.initial=false;
    screen[319][240]=0xffffff;
    row=288; s.phase=0;
    assert(!ct07_update(&lcd,row) && s.phase==0);
    screen[319][239]=0xffffff;
    broken=1;
    assert(ct07_update(&lcd,row)<0 && !cs.value && !old[320*240-1]);
    broken=0; s.phase=0;
    assert(!ct07_update(&lcd,row) && s.phase==6 && old[320*240-1]==65535);
    puts("CT07 LCD: 10 windows, RGB565, retry, padding, last pixel OK");
}
