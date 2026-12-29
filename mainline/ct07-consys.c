// SPDX-License-Identifier: GPL-2.0-only
/* First stage of CT07's integrated MT6735 WLAN port. Keep the MCU in reset.
 * No RF enable, download, DMA or writes to the HIF before WMT is available.
 */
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
	struct clk *bus;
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

static struct attribute *ct07_conn_attrs[] = {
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
