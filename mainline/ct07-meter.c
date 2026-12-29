// SPDX-License-Identifier: GPL-2.0-only
/* CT07 MT6328. No writes to the RTC, charger or fuel gauge. */
#include <linux/delay.h>
#include <linux/mfd/mt6328/registers.h>
#include <linux/mfd/mt6397/core.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/regmap.h>
#include <linux/rtc.h>

struct ct07_meter {
	struct regmap *map;
	struct mutex lock;
};

static int ct07_read_clock(struct device *dev, struct rtc_time *tm)
{
	struct ct07_meter *m = dev_get_drvdata(dev);
	unsigned int v[7], sec;
	int i, ret, tries;

	for (tries = 0; tries < 3; tries++) {
		for (i = 0; i < ARRAY_SIZE(v); i++) {
			ret = regmap_read(m->map, 0x400a + 2 * i, &v[i]);
			if (ret)
				return ret;
		}
		ret = regmap_read(m->map, 0x400a, &sec);
		if (ret)
			return ret;
		if (sec == v[0])
			break;
	}
	if (tries == 3)
		return -EAGAIN;
	tm->tm_sec = v[0] & 63;
	tm->tm_min = v[1] & 63;
	tm->tm_hour = v[2] & 31;
	tm->tm_mday = v[3] & 31;
	tm->tm_mon = (v[5] & 15) - 1;
	tm->tm_year = (v[6] & 127) + 68;
	ret = rtc_valid_tm(tm);
	if (!ret)
		rtc_time64_to_tm(rtc_tm_to_time64(tm), tm);
	return ret;
}

static const struct rtc_class_ops ct07_rtc_ops = {
	.read_time = ct07_read_clock,
};

static int ct07_batsns(struct ct07_meter *m, int *uv)
{
	static const struct {
		unsigned int reg, mask;
	} gates[] = {
		{ MT6328_AUXADC_CON0, BIT(15) },
		{ MT6328_AUXADC_CON12, BIT(7) },
		{ MT6328_TOP_CLKSQ, BIT(8) },
	};
	bool changed[ARRAY_SIZE(gates)];
	unsigned int adc;
	int i, ret, err;

	mutex_lock(&m->lock);
	for (i = 0; i < ARRAY_SIZE(gates); i++) {
		ret = regmap_update_bits_check(m->map, gates[i].reg,
					       gates[i].mask, gates[i].mask,
					       &changed[i]);
		if (ret)
			goto restore;
	}
	ret = regmap_write(m->map, MT6328_AUXADC_RQST0_SET, BIT(0));
	if (ret)
		goto restore;
	usleep_range(60, 120);
	ret = regmap_read_poll_timeout(m->map, MT6328_AUXADC_ADC23, adc,
				       adc & BIT(15), 1000, 40000);
	if (!ret)
		*uv = ((adc & 0x7fff) * 5400000ULL) >> 15;
restore:
	while (--i >= 0) {
		if (!changed[i])
			continue;
		err = regmap_clear_bits(m->map, gates[i].reg, gates[i].mask);
		if (!ret)
			ret = err;
	}
	mutex_unlock(&m->lock);
	return ret;
}

static int ct07_get(struct power_supply *psy, enum power_supply_property prop,
		    union power_supply_propval *val)
{
	struct ct07_meter *m = power_supply_get_drvdata(psy);
	unsigned int v;
	int ret;

	switch (prop) {
	case POWER_SUPPLY_PROP_ONLINE:
		ret = regmap_read(m->map, MT6328_CHR_CON0, &v);
		if (!ret)
			val->intval = !!(v & BIT(5));
		return ret;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		return ct07_batsns(m, &val->intval);
	default:
		return -EINVAL;
	}
}

static const enum power_supply_property bat_props[] = { POWER_SUPPLY_PROP_VOLTAGE_NOW };
static const enum power_supply_property usb_props[] = { POWER_SUPPLY_PROP_ONLINE };
static const struct power_supply_desc supplies[] = {
	{
		.name = "ct07-battery", .type = POWER_SUPPLY_TYPE_BATTERY,
		.properties = bat_props, .num_properties = ARRAY_SIZE(bat_props),
		.get_property = ct07_get,
	}, {
		.name = "ct07-usb", .type = POWER_SUPPLY_TYPE_USB,
		.properties = usb_props, .num_properties = ARRAY_SIZE(usb_props),
		.get_property = ct07_get,
	},
};

static int ct07_meter_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mt6397_chip *chip = dev_get_drvdata(dev->parent);
	struct power_supply_config cfg = {};
	struct ct07_meter *m;
	struct rtc_device *rtc;
	int i;

	if (!of_machine_is_compatible("ctyon,ct07"))
		return -ENODEV;
	m = devm_kzalloc(dev, sizeof(*m), GFP_KERNEL);
	if (!m)
		return -ENOMEM;
	m->map = chip->regmap;
	mutex_init(&m->lock);
	platform_set_drvdata(pdev, m);
	cfg.drv_data = m;
	for (i = 0; i < ARRAY_SIZE(supplies); i++) {
		struct power_supply *s = devm_power_supply_register(dev, &supplies[i], &cfg);

		if (IS_ERR(s))
			return PTR_ERR(s);
	}
	rtc = devm_rtc_allocate_device(dev);
	if (IS_ERR(rtc))
		return PTR_ERR(rtc);
	rtc->ops = &ct07_rtc_ops;
	rtc->range_max = mktime64(2095, 12, 31, 23, 59, 59);
	return devm_rtc_register_device(rtc);
}

static struct platform_driver ct07_meter_driver = {
	.driver = { .name = "ct07-meter" },
	.probe = ct07_meter_probe,
};
module_platform_driver(ct07_meter_driver);
MODULE_LICENSE("GPL");
