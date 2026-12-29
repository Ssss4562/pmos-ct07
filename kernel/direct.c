/*
 * CT07 console mode. The SPI panel has no physical DSI scanout.
 * fbcon draws into screen_base without issuing pan requests. Copy visible
 * rows, excluding stride padding, into a DMA-safe MSB-first SPI buffer.
 */
static struct task_struct *ct07_console_task;

static int ct07_console_loop(void *arg)
{
	struct fb_info *info = arg;
	u16 *tx;
	unsigned int age = 0, epoch = 0, sent = 0;
	int ret;

	tx = kzalloc(240 * 320 * sizeof(*tx), GFP_KERNEL | GFP_DMA);
	if (!tx) {
		pr_err("[CT07v2] no console buffer\n");
		return -ENOMEM;
	}
	while (!kthread_should_stop()) {
		unsigned int x, y, stride, yoff, red, blue;
		bool dirty = false;
		msleep(100);
		if (!ct07_lcm_ready()) {
			pr_warn_once("[CT07v2] console waiting for LCM probe\n");
			continue;
		}
		if (info->state != FBINFO_STATE_RUNNING)
			continue;

		stride = ACCESS_ONCE(info->fix.line_length);
		yoff = ACCESS_ONCE(info->var.yoffset);
		red = info->var.red.offset;
		blue = info->var.blue.offset;
		if (info->var.bits_per_pixel != 32 || info->var.xres != 240 ||
		    info->var.yres != 320 || stride < 960 || stride % 4 ||
		    info->screen_size / stride < 320 ||
		    yoff > info->screen_size / stride - 320 || red > 16 || blue > 16) {
			pr_warn_once("[CT07v2] unexpected console geometry\n");
			continue;
		}
		for (y = 0; y < 320; y++) {
			u32 __iomem *row = (u32 __iomem *)(info->screen_base +
							  (yoff + y) * stride);
			for (x = 0; x < 240; x++) {
				u32 p = readl_relaxed(row + x);
				u16 rgb = (((p >> red) & 0xf8) << 8) |
					  ((p >> 5) & 0x7e0) |
					  ((p >> (blue + 3)) & 31);
				u16 v = cpu_to_be16(rgb);
				if (tx[y * 240 + x] != v) {
					tx[y * 240 + x] = v;
					dirty = true;
				}
			}
		}
		if (!dirty && sent && epoch == ct07_lcm_spi_epoch && ++age < 50)
			continue;
		epoch = ct07_lcm_spi_epoch;
		ret = ct07_lcm_spi_send_rows((unsigned char *)tx, 0, 320, 240, true);
		if (ret) {
			pr_warn_ratelimited("[CT07v2] console SPI error %d\n", ret);
			sent = 0;
			msleep(500);
			continue;
		}
		age = 0;
		if (!sent)
			pr_warn("[CT07v2] console -> SPI OK stride=%u yoff=%u dirty=%d\n",
				stride, yoff, dirty);
		sent = 1;
	}
	kfree(tx);
	return 0;
}

