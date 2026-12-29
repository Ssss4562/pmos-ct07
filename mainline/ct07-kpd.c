// SPDX-License-Identifier: GPL-2.0-only
/* Poll the 5 x 16-bit KP_MEM registers; keep LK's matrix routing. */
#include <linux/module.h>
#include <linux/clk.h>
#include <linux/input.h>
#include <linux/io.h>
#include <linux/platform_device.h>

static const unsigned short ct07_keys[72] = {
	[0] = KEY_NUMERIC_POUND, [1] = KEY_5, [2] = KEY_3,
	[4] = KEY_6, [5] = KEY_0, [7] = KEY_SWITCHVIDEOMODE,
	[9] = KEY_VOLUMEUP, [10] = KEY_4, [11] = KEY_1,
	[13] = KEY_SEND, [14] = KEY_LEFT, [16] = KEY_7,
	[18] = KEY_VOLUMEDOWN, [19] = KEY_2, [20] = KEY_DOWN,
	[22] = KEY_9, [23] = KEY_8, [25] = KEY_OK,
	[37] = KEY_RIGHTALT, [38] = KEY_UP, [40] = KEY_RIGHT,
	[47] = KEY_CAMERA, [49] = KEY_LEFTALT,
};

static void ct07_poll(struct input_dev *dev)
{
	void __iomem *base = input_get_drvdata(dev);
	unsigned int i;
	u16 state[5];

	for (i = 0; i < ARRAY_SIZE(state); i++)
		state[i] = readw(base + 4 + 4 * i);
	for (i = 0; i < ARRAY_SIZE(ct07_keys); i++)
		if (ct07_keys[i])
			input_report_key(dev, ct07_keys[i], !(state[i / 16] & BIT(i % 16)));
	input_sync(dev);
}

static int ct07_kpd_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct input_dev *input;
	void __iomem *base;
	struct clk *clk;
	int ret, i;

	base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(base))
		return PTR_ERR(base);
	clk = devm_clk_get_enabled(dev, NULL);
	if (IS_ERR(clk))
		return dev_err_probe(dev, PTR_ERR(clk), "KP clock\n");
	input = devm_input_allocate_device(dev);
	if (!input)
		return -ENOMEM;
	input->name = "mtk-kpd";
	input->id.bustype = BUS_HOST;
	input_set_drvdata(input, base);
	for (i = 0; i < ARRAY_SIZE(ct07_keys); i++)
		if (ct07_keys[i])
			input_set_capability(input, EV_KEY, ct07_keys[i]);
	ret = input_setup_polling(input, ct07_poll);
	if (ret)
		return ret;
	input_set_poll_interval(input, 20);
	writew(0x400, base + 0x18);
	writew(1, base + 0x24);
	return input_register_device(input);
}

static const struct of_device_id ct07_kpd_dt[] = {
	{ .compatible = "ctyon,ct07-keypad" }, { }
};
static struct platform_driver ct07_kpd_driver = {
	.driver = { .name = "ct07-keypad", .of_match_table = ct07_kpd_dt },
	.probe = ct07_kpd_probe,
};
module_platform_driver(ct07_kpd_driver);
MODULE_LICENSE("GPL");
