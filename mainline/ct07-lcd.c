// SPDX-License-Identifier: GPL-2.0-only
/* CT07 NV3029G. Keep LK's panel setup and transfer the changed rows via SPI0. */
#include <linux/module.h>
#include <linux/fb.h>
#include <linux/backlight.h>
#include <linux/gpio/consumer.h>
#include <linux/spi/spi.h>
#include <linux/vmalloc.h>
#include <linux/workqueue.h>

#define WIDTH 240
#define HEIGHT 320
#define STRIDE 1024
#define BLOCK_ROWS 32

struct ct07_lcd {
	struct spi_device *spi;
	struct gpio_desc *cs, *dc, *bl;
	struct delayed_work work;
	struct fb_info *info;
	u32 palette[16];
	__be16 *sent, *block;
	u8 *cmd;
	bool initial;
};

static int ct07_xfer(struct ct07_lcd *lcd, bool data, const void *buf, size_t len)
{
	gpiod_set_value_cansleep(lcd->dc, data);
	return spi_write(lcd->spi, buf, len);
}

static int ct07_cmd(struct ct07_lcd *lcd, u8 cmd, u16 first, u16 last)
{
	int ret;

	lcd->cmd[0] = cmd;
	ret = ct07_xfer(lcd, false, lcd->cmd, 1);
	if (ret || cmd == 0x2c || cmd == 0x29)
		return ret;
	lcd->cmd[0] = first >> 8;
	lcd->cmd[1] = first;
	lcd->cmd[2] = last >> 8;
	lcd->cmd[3] = last;
	return ct07_xfer(lcd, true, lcd->cmd, 4);
}

static int ct07_update(struct ct07_lcd *lcd, unsigned int y)
{
	unsigned int x, r;
	__be16 *sent = lcd->sent + y * WIDTH;
	size_t len = BLOCK_ROWS * WIDTH * 2;
	int ret;

	for (r = 0; r < BLOCK_ROWS; ++r) {
		u32 *row = (u32 *)(lcd->info->screen_buffer + (y + r) * STRIDE);

		for (x = 0; x < WIDTH; ++x) {
			u32 c = READ_ONCE(row[x]);
			u16 rgb = ((c >> 8) & 0xf800) | ((c >> 5) & 0x7e0) |
				  ((c >> 3) & 0x1f);

			lcd->block[r * WIDTH + x] = cpu_to_be16(rgb);
		}
	}
	if (!lcd->initial && !memcmp(sent, lcd->block, len))
		return 0;

	gpiod_set_value_cansleep(lcd->cs, 1);
	ret = ct07_cmd(lcd, 0x2a, 0, WIDTH - 1);
	if (!ret)
		ret = ct07_cmd(lcd, 0x2b, y, y + BLOCK_ROWS - 1);
	if (!ret)
		ret = ct07_cmd(lcd, 0x2c, 0, 0);
	if (!ret)
		ret = ct07_xfer(lcd, true, lcd->block, len);
	gpiod_set_value_cansleep(lcd->cs, 0);
	if (!ret)
		memcpy(sent, lcd->block, len);
	return ret;
}

static void ct07_refresh(struct work_struct *work)
{
	struct ct07_lcd *lcd = container_of(to_delayed_work(work), struct ct07_lcd, work);
	int ret = 0;
	unsigned int y;

	for (y = 0; y < HEIGHT; y += BLOCK_ROWS) {
		ret = ct07_update(lcd, y);
		if (ret)
			break;
	}
	if (!ret && lcd->initial) {
		gpiod_set_value_cansleep(lcd->cs, 1);
		ret = ct07_cmd(lcd, 0x29, 0, 0);
		gpiod_set_value_cansleep(lcd->cs, 0);
	}
	if (ret) {
		dev_err_ratelimited(&lcd->spi->dev, "SPI transfer failed: %d\n", ret);
	} else if (lcd->initial) {
		lcd->initial = false;
		dev_info(&lcd->spi->dev, "CT07 first SPI frame sent\n");
	}
	schedule_delayed_work(&lcd->work, msecs_to_jiffies(ret ? 1000 : 80));
}

static int ct07_palette(unsigned int n, unsigned int r, unsigned int g,
			unsigned int b, unsigned int a, struct fb_info *info)
{
	if (n >= 16)
		return -EINVAL;
	((u32 *)info->pseudo_palette)[n] = ((r >> 8) << 16) | (g & 0xff00) | (b >> 8);
	return 0;
}

static int ct07_mmap(struct fb_info *info, struct vm_area_struct *vma)
{
	return remap_vmalloc_range(vma, info->screen_buffer, vma->vm_pgoff);
}

static void ct07_destroy(struct fb_info *info)
{
	vfree(info->screen_buffer);
	fb_dealloc_cmap(&info->cmap);
	framebuffer_release(info);
}

static const struct fb_ops ct07_ops = {
	.owner = THIS_MODULE,
	__FB_DEFAULT_SYSMEM_OPS_RDWR,
	__FB_DEFAULT_SYSMEM_OPS_DRAW,
	.fb_setcolreg = ct07_palette,
	.fb_mmap = ct07_mmap,
	.fb_destroy = ct07_destroy,
};

static int ct07_brightness(struct backlight_device *bd)
{
	struct ct07_lcd *lcd = bl_get_data(bd);

	gpiod_set_value_cansleep(lcd->bl, !!backlight_get_brightness(bd));
	return 0;
}

static const struct backlight_ops ct07_bl_ops = {
	.update_status = ct07_brightness,
};

static int ct07_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct backlight_device *bd;
	const struct backlight_properties props = {
		.type = BACKLIGHT_RAW, .max_brightness = 1, .brightness = 1,
	};
	struct ct07_lcd *lcd;
	struct fb_info *info;
	int ret;

	BUILD_BUG_ON(HEIGHT % BLOCK_ROWS);
	lcd = devm_kzalloc(dev, sizeof(*lcd), GFP_KERNEL);
	if (!lcd)
		return -ENOMEM;
	lcd->spi = spi;
	lcd->cs = devm_gpiod_get(dev, "select", GPIOD_OUT_LOW);
	if (IS_ERR(lcd->cs))
		return dev_err_probe(dev, PTR_ERR(lcd->cs), "CS\n");
	lcd->dc = devm_gpiod_get(dev, "dc", GPIOD_OUT_HIGH);
	if (IS_ERR(lcd->dc))
		return dev_err_probe(dev, PTR_ERR(lcd->dc), "DC\n");
	lcd->bl = devm_gpiod_get(dev, "backlight", GPIOD_OUT_HIGH);
	if (IS_ERR(lcd->bl))
		return dev_err_probe(dev, PTR_ERR(lcd->bl), "backlight\n");
	bd = devm_backlight_device_register(dev, "ct07", dev, lcd, &ct07_bl_ops, &props);
	if (IS_ERR(bd))
		return PTR_ERR(bd);
	lcd->cmd = devm_kzalloc(dev, 8, GFP_KERNEL);
	lcd->block = devm_kmalloc(dev, WIDTH * BLOCK_ROWS * 2, GFP_KERNEL);
	lcd->sent = devm_kmalloc(dev, WIDTH * HEIGHT * 2, GFP_KERNEL);
	if (!lcd->cmd || !lcd->block || !lcd->sent)
		return -ENOMEM;
	info = framebuffer_alloc(0, dev);
	if (!info)
		return -ENOMEM;
	info->screen_buffer = vmalloc_user(STRIDE * HEIGHT);
	if (!info->screen_buffer) {
		framebuffer_release(info);
		return -ENOMEM;
	}
	info->fix = (struct fb_fix_screeninfo) {
		.id = "ct07-spi", .type = FB_TYPE_PACKED_PIXELS,
		.visual = FB_VISUAL_TRUECOLOR, .line_length = STRIDE,
		.smem_len = STRIDE * HEIGHT, .accel = FB_ACCEL_NONE,
	};
	info->var = (struct fb_var_screeninfo) {
		.xres = WIDTH, .xres_virtual = WIDTH, .yres = HEIGHT, .yres_virtual = HEIGHT,
		.bits_per_pixel = 32, .red = {16,8,0}, .green = {8,8,0}, .blue = {0,8,0},
		.activate = FB_ACTIVATE_NOW, .width = -1, .height = -1,
		.vmode = FB_VMODE_NONINTERLACED, .pixclock = 100000,
	};
	info->flags |= FBINFO_VIRTFB;
	info->screen_size = STRIDE * HEIGHT;
	info->pseudo_palette = lcd->palette;
	info->fbops = &ct07_ops;
	lcd->info = info;
	lcd->initial = true;
	ret = fb_alloc_cmap(&info->cmap, 16, 0);
	if (!ret)
		ret = register_framebuffer(info);
	if (ret) {
		ct07_destroy(info);
		return ret;
	}
	spi_set_drvdata(spi, lcd);
	INIT_DELAYED_WORK(&lcd->work, ct07_refresh);
	schedule_delayed_work(&lcd->work, 0);
	return 0;
}

static void ct07_remove(struct spi_device *spi)
{
	struct ct07_lcd *lcd = spi_get_drvdata(spi);

	cancel_delayed_work_sync(&lcd->work);
	unregister_framebuffer(lcd->info);
}

static const struct of_device_id ct07_matches[] = {
	{ .compatible = "ctyon,ct07-lcd" }, { }
};
static const struct spi_device_id ct07_ids[] = {
	{ "ct07-lcd", 0 }, { }
};
static struct spi_driver ct07_driver = {
	.driver = { .name = "ct07-lcd", .of_match_table = ct07_matches },
	.id_table = ct07_ids,
	.probe = ct07_probe,
	.remove = ct07_remove,
};
module_spi_driver(ct07_driver);
MODULE_LICENSE("GPL");
