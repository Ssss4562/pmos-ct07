// SPDX-License-Identifier: GPL-2.0-only
/* CT07 camera power and SP0A09 identification only. No stream or DMA. */
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>

struct ct07_cam {
	struct mutex lock;
	struct gpio_desc *rst[2], *pdn[2];
	struct regulator *io, *ana;
	struct clk_bulk_data clocks[5];
	struct i2c_adapter *bus;
	void __iomem *tg;
};

static int ct07_detect(struct i2c_adapter *bus, u16 addr)
{
	struct i2c_client *client;
	int hi, lo, ret;

	client = i2c_new_dummy_device(bus, addr);
	if (IS_ERR(client))
		return PTR_ERR(client);
	/* Fresh power cycle, sensor page zero. Do not write the mode table. */
	hi = i2c_smbus_read_byte_data(client, 0xa0);
	if (hi < 0) {
		ret = hi;
		goto out;
	}
	lo = i2c_smbus_read_byte_data(client, 0xb0);
	ret = lo < 0 ? lo : (hi << 8) | lo;
out:
	i2c_unregister_device(client);
	return ret;
}

static ssize_t sensor_id_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct ct07_cam *c = dev_get_drvdata(dev);
	unsigned int saved;
	int ret, id, alt;

	mutex_lock(&c->lock);
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		goto unlock;
	ret = clk_bulk_prepare_enable(ARRAY_SIZE(c->clocks), c->clocks);
	if (ret)
		goto suspend;
	if (clk_get_rate(c->clocks[0].clk) != 48000000) {
		ret = -ERANGE;
		goto disable;
	}
	/* 48 MHz CAMTG, divide by two. Bit 29 gates MCLK1 on MT6735 D1. */
	saved = readl(c->tg);
	writel(BIT(29) | 1, c->tg);
	ret = regulator_enable(c->io);
	if (ret)
		goto gate;
	msleep(10);
	ret = regulator_enable(c->ana);
	if (ret)
		goto io_off;
	msleep(15);
	gpiod_set_value_cansleep(c->rst[0], 0);
	gpiod_set_value_cansleep(c->pdn[0], 0);
	msleep(12);
	id = ct07_detect(c->bus, 0x21);
	if (id == 0x0a09 || id == 0x0a0b) {
		ret = sysfs_emit(buf, "0x21 0x%04x\n", id);
	} else {
		alt = ct07_detect(c->bus, 0x3c);
		if (alt == 0x0a09 || alt == 0x0a0b) {
			ret = sysfs_emit(buf, "0x3c 0x%04x\n", alt);
		} else {
			dev_info_ratelimited(dev, "sensor ID at 0x21: %d, 0x3c: %d\n", id, alt);
			ret = -ENODEV;
		}
	}
	gpiod_set_value_cansleep(c->pdn[0], 1);
	gpiod_set_value_cansleep(c->rst[0], 1);
	regulator_disable(c->ana);
io_off:
	regulator_disable(c->io);
gate:
	writel(saved, c->tg);
disable:
	clk_bulk_disable_unprepare(ARRAY_SIZE(c->clocks), c->clocks);
suspend:
	pm_runtime_put_sync_suspend(dev);
unlock:
	mutex_unlock(&c->lock);
	return ret;
}
static DEVICE_ATTR_ADMIN_RO(sensor_id);

static void ct07_put_bus(void *data)
{
	i2c_put_adapter(data);
}

static int ct07_camera_probe(struct platform_device *pdev)
{
	static const char * const names[] = { "camtg", "smi", "cam", "tg", "sensor" };
	struct device *dev = &pdev->dev;
	struct ct07_cam *c;
	struct device_node *node;
	int i, ret;

	c = devm_kzalloc(dev, sizeof(*c), GFP_KERNEL);
	if (!c)
		return -ENOMEM;
	mutex_init(&c->lock);
	platform_set_drvdata(pdev, c);
	node = of_parse_phandle(dev->of_node, "i2c-bus", 0);
	if (!node)
		return -EINVAL;
	c->bus = of_get_i2c_adapter_by_node(node);
	of_node_put(node);
	if (!c->bus)
		return -EPROBE_DEFER;
	ret = devm_add_action_or_reset(dev, ct07_put_bus, c->bus);
	if (ret)
		return ret;
	c->tg = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(c->tg))
		return PTR_ERR(c->tg);
	for (i = 0; i < ARRAY_SIZE(names); i++)
		c->clocks[i].id = names[i];
	ret = devm_clk_bulk_get(dev, ARRAY_SIZE(c->clocks), c->clocks);
	if (ret)
		return dev_err_probe(dev, ret, "camera clocks\n");
	c->io = devm_regulator_get(dev, "vio");
	if (IS_ERR(c->io))
		return PTR_ERR(c->io);
	c->ana = devm_regulator_get(dev, "vana");
	if (IS_ERR(c->ana))
		return PTR_ERR(c->ana);
	ret = regulator_set_voltage(c->io, 1800000, 1800000);
	if (!ret)
		ret = regulator_set_voltage(c->ana, 2800000, 2800000);
	if (ret)
		return ret;
	for (i = 0; i < 2; i++) {
		c->rst[i] = devm_gpiod_get_index(dev, "reset", i, GPIOD_OUT_HIGH);
		if (IS_ERR(c->rst[i]))
			return PTR_ERR(c->rst[i]);
		c->pdn[i] = devm_gpiod_get_index(dev, "powerdown", i, GPIOD_OUT_HIGH);
		if (IS_ERR(c->pdn[i]))
			return PTR_ERR(c->pdn[i]);
	}
	ret = devm_pm_runtime_enable(dev);
	if (ret)
		return ret;
	return device_create_file(dev, &dev_attr_sensor_id);
}

static void ct07_camera_remove(struct platform_device *pdev)
{
	device_remove_file(&pdev->dev, &dev_attr_sensor_id);
}

static const struct of_device_id ct07_camera_dt[] = {
	{ .compatible = "ctyon,ct07-camera" }, {}
};
static struct platform_driver ct07_camera_driver = {
	.probe = ct07_camera_probe,
	.remove = ct07_camera_remove,
	.driver = { .name = "ct07-camera", .of_match_table = ct07_camera_dt },
};
module_platform_driver(ct07_camera_driver);
MODULE_LICENSE("GPL");
