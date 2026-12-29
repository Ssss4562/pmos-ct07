// SPDX-License-Identifier: GPL-2.0-only
/* CT07 diagnostic earlycon. Reuse the DRAM log header left by v3. */
#include <linux/console.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/serial_core.h>
#include <asm/early_ioremap.h>

#define CT07_BASE 0x43f00000
#define CT07_LEN  0x10000
static u8 __iomem *ring;
static u32 offset, capacity, pos, used;

static void ct07_write(struct console *con, const char *s, unsigned int len)
{
	u32 i;

	if (!ring)
		return;
	for (i = 0; i < len; ++i) {
		writeb_relaxed(s[i], ring + offset + pos);
		if (++pos == capacity)
			pos = 0;
	}
	used = min(used + len, capacity);
	writel(pos, ring + 52);
	writel(used, ring + 56);
	wmb();
}

static int __init ct07_log_init(struct earlycon_device *dev, const char *args)
{
	u8 __iomem *p = early_ioremap(CT07_BASE, CT07_LEN);

	if (!p)
		return -ENOMEM;
	offset = readl(p + 48);
	capacity = readl(p + 60);
	if (readl(p) != 0x43474244 || readl(p + 40) != CT07_LEN ||
	    offset < 512 || offset >= CT07_LEN || capacity != CT07_LEN - offset) {
		early_iounmap(p, CT07_LEN);
		return -ENODEV;
	}
	ring = p;
	dev->con->write = ct07_write;
	return 0;
}
EARLYCON_DECLARE(ctram, ct07_log_init);

static int __init ct07_log_remap(void)
{
	u8 __iomem *old = ring;

	if (old) {
		ring = ioremap(CT07_BASE, CT07_LEN);
		early_iounmap(old, CT07_LEN);
	}
	return 0;
}
early_initcall(ct07_log_remap);
