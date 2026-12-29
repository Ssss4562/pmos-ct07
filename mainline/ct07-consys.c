// SPDX-License-Identifier: GPL-2.0-only
/* CT07 MT6735 CONNSYS and polled WMT transport. */
#include <linux/mfd/syscon.h>
#include <crypto/sha2.h>
#include <linux/hex.h>
#include <linux/regmap.h>
#include <linux/clk.h>
#include <linux/firmware.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <linux/reset.h>
#include <linux/unaligned.h>

struct ct07_conn {
	struct clk *bus, *serial;
	struct reset_control *cpu;
	struct regmap *infra;
	void __iomem *btif, *hif;
	struct regulator *wifi, *bt;
	struct regulator *vcn18;
	void __iomem *mcu;
	struct mutex lock;
};

static ssize_t chip_id_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct ct07_conn *c = dev_get_drvdata(dev);
	unsigned int id;
	int ret;

	mutex_lock(&c->lock);
	ret = regulator_enable(c->vcn18);
	if (ret)
		goto unlock;
	usleep_range(150, 300);
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		goto rail;
	ret = clk_prepare_enable(c->bus);
	if (ret)
		goto suspend;
	ret = readl_poll_timeout(c->mcu + 8, id,
				 id == 0x321 || id == 0x335 || id == 0x337,
				 2000, 100000);
	clk_disable_unprepare(c->bus);
suspend:
	pm_runtime_put_sync_suspend(dev);
rail:
	regulator_disable(c->vcn18);
unlock:
	mutex_unlock(&c->lock);
	return ret ? ret : sysfs_emit(buf, "0x%04x\n", id);
}
static DEVICE_ATTR_RO(chip_id);

/* Gen2 divided firmware, 16-byte header then 16-byte section records. */
static ssize_t firmware_sections_show(struct device *dev, struct device_attribute *attr,
				      char *buf)
{
	const struct firmware *fw;
	u32 n, i, offset, size, addr;
	int ret;

	ret = request_firmware_direct(&fw, "WIFI_RAM_CODE_6735", dev);
	if (ret)
		return ret;
	ret = -EINVAL;
	if (fw->size < 16 || memcmp(fw->data, "MTKW", 4))
		goto out;
	n = get_unaligned_le32(fw->data + 8);
	if (!n || n > 64 || n > (fw->size - 16) / 16)
		goto out;
	for (i = 0; i < n; i++) {
		const u8 *p = fw->data + 16 + i * 16;

		offset = get_unaligned_le32(p);
		size = get_unaligned_le32(p + 8);
		addr = get_unaligned_le32(p + 12);
		if (!size || offset < 16 + n * 16 || offset > fw->size ||
		    size > fw->size - offset || size - 1 > U32_MAX - addr)
			goto out;
	}
	ret = sysfs_emit(buf, "%u\n", n);
out:
	release_firmware(fw);
	return ret;
}
static DEVICE_ATTR_RO(firmware_sections);

/* STP mandatory mode on BTIF, no DMA, one outstanding WMT transaction. */
static int stp_get(struct ct07_conn *c, u8 *byte)
{
	void __iomem *b = c->btif;
	unsigned int status;
	int ret;

	ret = readl_poll_timeout_atomic(b + 8, status, (status & 4) ||
				 (readl(b + 0x14) & 1), 1, 150);
	if (ret)
		ret = readl_poll_timeout(b + 8, status, (status & 4) ||
					 (readl(b + 0x14) & 1), 200, 1500000);
	if (!ret)
		*byte = readb(b);
	return ret;
}

/* BTIF can pad a response or report a separate debug frame (task 5). */
static int stp_response(struct ct07_conn *c, u8 *evt, size_t count, u8 op)
{
	unsigned long until = jiffies + 2 * HZ;
	u8 buf[4], byte;
	int frame, i, len, ret;

	for (frame = 0; frame < 8; frame++) {
		for (i = 0; i < 8; i++) {
			ret = stp_get(c, &buf[0]);
			if (ret)
				return ret;
			if (buf[0])
				break;
		}
		if (buf[0] != 0x80)
			return -EPROTO;
		for (i = 1; i < 4; i++) {
			ret = stp_get(c, &buf[i]);
			if (ret)
				return ret;
		}
		len = ((buf[1] & 15) << 8) | buf[2];
		if ((buf[1] >> 4) == 4) {
			if (len != count)
				return -EMSGSIZE;
		} else if ((buf[1] >> 4) != 5 || len > 1024) {
			return -EPROTO;
		}
		for (i = 0; i < len + 2; i++) {
			if (time_after(jiffies, until))
				return -ETIMEDOUT;
			ret = stp_get(c, &byte);
			if (ret)
				return ret;
			if (i < len && (buf[1] >> 4) == 4)
				evt[i] = byte;
		}
		if ((buf[1] >> 4) == 4)
			return evt[0] == 2 && evt[1] == op && evt[4] == 0 &&
			       get_unaligned_le16(evt + 2) == count - 4 ? 0 : -EPROTO;
	}
	return -EIO;
}

static int stp_xfer(struct ct07_conn *c, const u8 *cmd, size_t n, u8 *evt, size_t count)
{
	void __iomem *b = c->btif;
	u8 header[] = {0x80, 0x40 | (n >> 8), n, 0};
	int i, ret;
	u32 status;

	if (n > 1005 || n < 4 || count < 5 || count > 16)
		return -EINVAL;
	for (i = 0; i < n + 6; i++) {
		ret = readl_poll_timeout_atomic(b + 0x14, status, status & BIT(5), 1, 1000);
		if (ret)
			return ret;
		writeb(i < 4 ? header[i] : i < n + 4 ? cmd[i - 4] : 0, b);
	}
	ret = stp_response(c, evt, count, cmd[1]);
	if (ret)
		pr_err("ct07-stp: op=%02x bytes=%zu err=%d lsr=%x\n",
		       cmd[1], n, ret, readl(b + 0x14));
	return ret;
}

static int rom_patch(struct ct07_conn *c, const struct firmware *fw)
{
	u8 addr[] = {1,8,16,0, 1,1,0,1, 0x40,2,9,2, 0,0,0,0, 255,255,255,255};
	u8 reset[] = {1,7,1,0,4};
	u8 evt[8], *cmd;
	size_t pos, size;
	int ret;

	ret = stp_xfer(c, addr, sizeof(addr), evt, 8);
	if (ret)
		return ret;
	addr[8] = 0xc8;
	addr[9] = 4;
	memcpy(addr + 13, fw->data + 25, 3);
	ret = stp_xfer(c, addr, sizeof(addr), evt, 8);
	if (ret)
		return ret;
	cmd = kmalloc(1005, GFP_KERNEL);
	if (!cmd)
		return -ENOMEM;
	for (pos = 28; pos < fw->size; pos += size) {
		size = min_t(size_t, 1000, fw->size - pos);
		cmd[0] = 1;
		cmd[1] = 1;
		put_unaligned_le16(size + 1, cmd + 2);
		cmd[4] = pos + size == fw->size ? 3 : pos == 28 ? 1 : 2;
		memcpy(cmd + 5, fw->data + pos, size);
		ret = stp_xfer(c, cmd, size + 5, evt, 5);
		if (ret)
			break;
		cond_resched();
	}
	kfree(cmd);
	if (ret) {
		pr_err("ct07-stp: patch error at byte %zu\n", pos);
		return ret;
	}
	ret = stp_xfer(c, reset, sizeof(reset), evt, 5);
	if (!ret)
		msleep(25);
	return ret;
}

/* The two MT6735 ROM clock commands bracket both patch downloads. */
static int patch_clock(struct ct07_conn *c, bool fast)
{
	u8 ctl[] = {1,8,16,0, 1,1,0,1, 0x34,3,0,0x80, 0,0,0,0, 255,255,255,255};
	u8 rate[] = {1,8,16,0, 1,1,0,1, 0x0c,1,0,0x80, 0,0x4d,0x84,0, 255,255,255,255};
	u8 evt[8];
	int ret;

	ctl[14] = fast;
	rate[12] = fast ? 0x59 : 0;
	ret = stp_xfer(c, fast ? ctl : rate, sizeof(ctl), evt, 8);
	return ret ?: stp_xfer(c, fast ? rate : ctl, sizeof(ctl), evt, 8);
}

static int wmt_wifi_test(struct device *dev, struct ct07_conn *c)
{
	static const char * const hashes[] = {
		"8de6f9c3e54d6c08cde48f22881c30f335b8dcf754885eabf5acec285dc8b527",
		"cda803816b9480e2d4d24974107d13ec5d5ebd41f7141ee128d5194633fd330e",
	};
	static const char * const names[] = { "ROMv2_lm_patch_1_1_hdr.bin", "ROMv2_lm_patch_1_0_hdr.bin" };
	const struct firmware *fw[2] = {};
	u8 hash[32], expected[32], evt[8], wifi[] = {1,6,2,0,3,1};
	static const u8 calibrate[] = {1, 0x14, 1, 0, 1};
	unsigned int wcir;
	int i, ret;

	for (i = 0; i < 2; i++) {
		ret = request_firmware_direct(&fw[i], names[i], dev);
		if (ret)
			goto out;
		sha256(fw[i]->data, fw[i]->size, hash);
		if (hex2bin(expected, hashes[i], 32) || memcmp(hash, expected, 32) ||
		    fw[i]->size < 28 || fw[i]->data[24] != 0x21 + i) {
			ret = -EINVAL;
			goto out;
		}
	}
	ret = patch_clock(c, true);
	if (ret)
		goto out;
	for (i = 0; i < 2; i++) {
		ret = rom_patch(c, fw[i]);
		if (ret)
			goto out;
		dev_info(dev, "WMT patch %d acknowledged (%zu bytes)\n", i+1, fw[i]->size - 28);
	}
	ret = patch_clock(c, false);
	if (ret)
		goto out;
	ret = regulator_set_voltage(c->bt, 3300000, 3300000);
	if (!ret)
		ret = regulator_set_voltage(c->wifi, 3300000, 3300000);
	if (ret)
		goto out;
	ret = regulator_enable(c->wifi);
	if (ret)
		goto out;
	ret = regulator_enable(c->bt);
	if (!ret) {
		ret = stp_xfer(c, calibrate, sizeof(calibrate), evt, 6);
		regulator_disable(c->bt);
		if (!ret && evt[5] != 1)
			ret = -EPROTO;
	}
	if (!ret)
		ret = stp_xfer(c, wifi, sizeof(wifi), evt, 5);
	if (!ret) {
		usleep_range(5000, 7000);
		wcir = readl(c->hif);
		dev_info(dev, "WLAN enabled, WCIR=%08x\n", wcir);
		wifi[5] = 0;
		ret = stp_xfer(c, wifi, sizeof(wifi), evt, 5);
		if (!ret && (!wcir || wcir == U32_MAX))
			ret = -ENODEV;
	}
	regulator_disable(c->wifi);
out:
	release_firmware(fw[0]);
	release_firmware(fw[1]);
	return ret;
}
static int wmt_run(struct device *dev, bool test_wifi)
{
	struct ct07_conn *c = dev_get_drvdata(dev);
	static const u8 read_id[] = {1,8,16,0, 2,1,0,1, 8,0,0,0x80, 0,0,0,0, 0xff,0xff,0,0};
	void __iomem *b = c->btif;
	unsigned int old, id;
	u8 evt[16];
	int ret;

	mutex_lock(&c->lock);
	ret = regmap_read(c->infra, 0x320, &old);
	if (ret)
		goto unlock;
	/* MT6735: redirect the ROM's EMI aperture into CT07's reserved firmware area. */
	ret = regmap_update_bits(c->infra, 0x320, 0x1fff, 0x15fc);
	if (ret)
		goto unlock;
	ret = regmap_read(c->infra, 0x320, &id);
	if (ret || (id & 0x1fff) != 0x15fc) {
		ret = ret ?: -EIO;
		goto unmap;
	}
	ret = regulator_enable(c->vcn18);
	if (ret)
		goto unmap;
	usleep_range(150, 300);
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		goto rail;
	ret = clk_prepare_enable(c->bus);
	if (ret)
		goto suspend;
	ret = readl_poll_timeout(c->mcu + 8, id, id == 0x321, 2000, 100000);
	if (ret)
		goto bus;
	ret = clk_prepare_enable(c->serial);
	if (ret)
		goto bus;
	writel(readl(c->mcu + 0x110) | BIT(18), c->mcu + 0x110);
	ret = reset_control_deassert(c->cpu);
	if (ret)
		goto serial;
	msleep(25);
	writel(0, b + 4);
	writel(0, b + 0xc);
	writel(1, b + 0x6c);
	writel(6, b + 8);
	writel(0, b + 8);
	writel(0x18, b + 0x60);
	writel(4, b + 0x4c);
	writel(0, b + 0x48);
	writel(1, b + 4);
	writel(0, b + 0x64);
	usleep_range(64, 96);
	writel(1, b + 0x64);
	usleep_range(1000, 1500);
	ret = stp_xfer(c, read_id, sizeof(read_id), evt, sizeof(evt));
	if (!ret && (get_unaligned_le32(evt + 8) != 0x80000008 ||
		     get_unaligned_le16(evt + 12) != 0x321))
		ret = -EPROTO;
	if (!ret && test_wifi)
		ret = wmt_wifi_test(dev, c);
	writel(0, b + 4);
	reset_control_assert(c->cpu);
serial:
	clk_disable_unprepare(c->serial);
bus:
	clk_disable_unprepare(c->bus);
suspend:
	pm_runtime_put_sync_suspend(dev);
rail:
	regulator_disable(c->vcn18);
unmap:
	regmap_update_bits(c->infra, 0x320, 0x1fff, old);
unlock:
	mutex_unlock(&c->lock);
	return ret;
}
static ssize_t wmt_id_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int ret = wmt_run(dev, false);

	return ret ? ret : sysfs_emit(buf, "0x0321\n");
}
static DEVICE_ATTR_ADMIN_RO(wmt_id);

static ssize_t wlan_probe_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count)
{
	int ret;

	if (!sysfs_streq(buf, "1"))
		return -EINVAL;
	ret = wmt_run(dev, true);
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(wlan_probe);

static struct attribute *ct07_conn_attrs[] = {
	&dev_attr_wmt_id.attr, &dev_attr_wlan_probe.attr,
	&dev_attr_chip_id.attr, &dev_attr_firmware_sections.attr, NULL,
};
ATTRIBUTE_GROUPS(ct07_conn);

static int ct07_conn_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct reset_control *cpu;
	struct ct07_conn *c;
	int ret;

	c = devm_kzalloc(dev, sizeof(*c), GFP_KERNEL);
	if (!c)
		return -ENOMEM;
	c->mcu = devm_platform_ioremap_resource_byname(pdev, "mcu");
	if (IS_ERR(c->mcu))
		return PTR_ERR(c->mcu);
	c->bus = devm_clk_get(dev, "bus");
	if (IS_ERR(c->bus))
		return dev_err_probe(dev, PTR_ERR(c->bus), "CONNMCU bus\n");
	c->vcn18 = devm_regulator_get(dev, "vcn18");
	if (IS_ERR(c->vcn18))
		return dev_err_probe(dev, PTR_ERR(c->vcn18), "VCN18\n");
	cpu = devm_reset_control_get_exclusive(dev, "cpu");
	if (IS_ERR(cpu))
		return dev_err_probe(dev, PTR_ERR(cpu), "CONN MCU reset\n");
	c->cpu = cpu;
	c->bt = devm_regulator_get(dev, "vcn33-bt");
	if (IS_ERR(c->bt))
		return PTR_ERR(c->bt);
	c->wifi = devm_regulator_get(dev, "vcn33-wifi");
	if (IS_ERR(c->wifi))
		return PTR_ERR(c->wifi);
	c->hif = devm_platform_ioremap_resource_byname(pdev, "hif");
	if (IS_ERR(c->hif))
		return PTR_ERR(c->hif);
	c->serial = devm_clk_get(dev, "btif");
	if (IS_ERR(c->serial))
		return PTR_ERR(c->serial);
	c->infra = syscon_regmap_lookup_by_phandle(dev->of_node, "mediatek,infra");
	if (IS_ERR(c->infra))
		return PTR_ERR(c->infra);
	c->btif = devm_platform_ioremap_resource_byname(pdev, "btif");
	if (IS_ERR(c->btif))
		return PTR_ERR(c->btif);
	ret = reset_control_assert(cpu);
	if (ret)
		return ret;
	mutex_init(&c->lock);
	platform_set_drvdata(pdev, c);
	return devm_pm_runtime_enable(dev);
}

static const struct of_device_id ct07_conn_dt[] = {
	{ .compatible = "ctyon,ct07-consys" }, {}
};
static struct platform_driver ct07_conn_driver = {
	.probe = ct07_conn_probe,
	.driver = {
		.name = "ct07-consys",
		.of_match_table = ct07_conn_dt,
		.dev_groups = ct07_conn_groups,
	},
};
module_platform_driver(ct07_conn_driver);
MODULE_FIRMWARE("WIFI_RAM_CODE_6735");
MODULE_LICENSE("GPL");
