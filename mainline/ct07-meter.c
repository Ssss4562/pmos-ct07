// SPDX-License-Identifier: GPL-2.0-only
/* CT07 MT6328. RTC, AUXADC and supervised USB charging. */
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
	struct delayed_work work;
	unsigned long until;
	bool charging;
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

static int adc_read(struct ct07_meter *m, unsigned int ch, int *uv)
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

	static const unsigned int regs[] = { MT6328_AUXADC_ADC23, MT6328_AUXADC_ADC25,
		MT6328_AUXADC_ADC2, MT6328_AUXADC_ADC3 };
	for (i = 0; i < ARRAY_SIZE(gates); i++) {
		ret = regmap_update_bits_check(m->map, gates[i].reg,
					       gates[i].mask, gates[i].mask,
					       &changed[i]);
		if (ret)
			goto restore;
	}
	ret = regmap_write(m->map, MT6328_AUXADC_RQST0_SET, BIT(ch));
	if (ret)
		goto restore;
	usleep_range(60, 120);
	ret = regmap_read_poll_timeout(m->map, regs[ch], adc,
				       adc & BIT(15), 1000, 40000);
	if (!ret)
		*uv = ch < 2 ? ((adc & 0x7fff) * 5400000ULL) >> 15 :
			((adc & 0xfff) * 1800000ULL) >> 12;
restore:
	while (--i >= 0) {
		if (!changed[i])
			continue;
		err = regmap_clear_bits(m->map, gates[i].reg, gates[i].mask);
		if (!ret)
			ret = err;
	}

	return ret;
}

/* Channel assignments and NTC curve from CT07's boot DT and MT6328 AUXADC. */
static int temperature(int uv)
{
	static const int ohms[] = {
		68237, 53650, 42506, 33892, 27219, 22021, 17926, 14674, 12081,
		10000, 8315, 6948, 5834, 4917, 4161, 3535, 3014
	};
	int r, i;

	if (uv < 200000 || uv > 1500000)
		return -1000;
	r = div_s64(16900LL * uv, 1800000 - uv);
	for (i = 1; i < ARRAY_SIZE(ohms); i++)
		if (r >= ohms[i])
			return -200 + (i - 1) * 50 +
				(ohms[i - 1] - r) * 50 / (ohms[i - 1] - ohms[i]);
	return 650;
}

static int sample(struct ct07_meter *m, int *bat, int *usb, int *temp, int *drop)
{
	int t, v, s, ret;

	ret = adc_read(m, 0, bat);
	if (!ret)
		ret = adc_read(m, 1, &s);
	if (!ret)
		ret = adc_read(m, 2, &v);
	if (!ret)
		ret = adc_read(m, 3, &t);
	if (ret)
		return ret;
	*usb = v * 369 / 39;
	*temp = temperature(t);
	*drop = s - *bat;
	return 0;
}

/* Disable the current path first. Leave hardware overvoltage guards intact. */
static void stop_charge(struct ct07_meter *m)
{
	int ret;

	m->charging = false;
	ret = regmap_clear_bits(m->map, MT6328_CHR_CON0, BIT(3) | BIT(4));
	if (ret) /* leave the charger watchdog armed on bus failure */
		return;
	regmap_clear_bits(m->map, MT6328_CHR_CON13, BIT(4));
	regmap_clear_bits(m->map, MT6328_CHR_CON15, BIT(0));
}

/* One short, explicitly requested USB session. No automatic retries. */
static int check_charge(struct ct07_meter *m)
{
	unsigned int usb, ov, absent;
	int bat, vbus, temp, drop, ret;

	ret = regmap_read(m->map, MT6328_CHR_CON0, &usb);
	if (!ret)
		ret = regmap_read(m->map, MT6328_CHR_CON6, &ov);
	if (!ret)
		ret = regmap_read(m->map, MT6328_CHR_CON41, &absent);
	if (!ret)
		ret = sample(m, &bat, &vbus, &temp, &drop);
	if (ret)
		return ret;
	if (!(usb & BIT(5)) || (usb & BIT(7)) || (ov & BIT(6)) || (absent & 1))
		return -ENODEV;
	if (bat < 3500000 || bat >= 4020000 || temp < 120 || temp > 380 ||
	    vbus < 4650000 || vbus > 5300000 || drop > 30000)
		return -ERANGE;
	if (m->charging && ((usb & 0x19) != 0x19 || !(ov & 1)))
		return -EIO;
	return 0;
}

static int kick(struct ct07_meter *m)
{
	int ret;

	ret = regmap_write_bits(m->map, MT6328_CHR_CON13, 0x11f, 0x110);
	if (ret)
		return ret;
	return regmap_write_bits(m->map, MT6328_CHR_CON15, 3, 3);
}

static int start_charge(struct ct07_meter *m)
{
	/* charging_hw_pmic.c settings, lower CC (300 mA) and CV (4.05 V). */
	static const struct { u16 reg, mask, value; } cfg[] = {
		{ MT6328_CHR_CON16, 0x0c, 4 },
		{ MT6328_CHR_CON20, 0x03, 3 },
		{ MT6328_CHR_CON25, 0x02, 0 },
		{ MT6328_CHR_CON1, 0xf0, 0x90 },
		{ MT6328_CHR_CON0, 0x01, 1 },
		{ MT6328_CHR_CON6, 0x0f, 5 },
		{ MT6328_CHR_CON3, 0x1f, 5 },
		{ MT6328_CHR_CON4, 0x0f, 13 },
		{ MT6328_CHR_CON22, 0x77, 0x21 },
		{ MT6328_CHR_CON23, 0x77, 0x14 },
		{ MT6328_CHR_CON24, 0x3f, 1 },
		{ MT6328_CHR_CON25, 0x80, 0x80 },
		{ MT6328_CHR_CON2, 0x08, 0x08 },
		{ MT6328_CHR_CON25, 0x04, 0x04 },
		{ MT6328_CHR_CON25, 0x40, 0x40 },
		{ MT6328_CHR_CON2, 0x02, 0x02 },
	};
	unsigned int v;
	int i, ret = check_charge(m);

	if (ret)
		return ret;
	/* Arm and acknowledge the charger watchdog before enabling current sense. */
	ret = regmap_clear_bits(m->map, MT6328_TOP_CKPDN_CON2, BIT(7));
	if (!ret)
		ret = regmap_update_bits(m->map, MT6328_CHR_CON13, 0x1f, 0x10);
	if (!ret)
		ret = regmap_write_bits(m->map, MT6328_CHR_CON15, 3, 3);
	if (!ret)
		ret = kick(m);
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(cfg); i++) {
		ret = regmap_write_bits(m->map, cfg[i].reg, cfg[i].mask, cfg[i].value);
		if (!ret) {
			usleep_range(500, 1000);
			ret = regmap_read(m->map, cfg[i].reg, &v);
		}
		if (ret || (v & cfg[i].mask) != cfg[i].value) {
			pr_err("ct07-meter: reg %x got %x want %x/%x err %d\n",
			       cfg[i].reg, v, cfg[i].value, cfg[i].mask, ret);
			return ret ?: -EIO;
		}
	}
	ret = regmap_read(m->map, MT6328_CHR_CON13, &v);
	if (ret || (v & 0x1f) != 0x10) {
		pr_err("ct07-meter: watchdog %x err %d\n", v, ret);
		return ret ?: -EIO;
	}
	ret = regmap_read(m->map, MT6328_CHR_CON25, &v);
	if (ret || (v & 0xc6) != 0xc4)
		return ret ?: -EIO;
	return regmap_set_bits(m->map, MT6328_CHR_CON0, 0x18);
}

static void monitor(struct work_struct *work)
{
	struct ct07_meter *m = container_of(to_delayed_work(work), struct ct07_meter, work);
	int ret;

	mutex_lock(&m->lock);
	if (m->charging) {
		ret = time_after_eq(jiffies, m->until) ? -ETIME : check_charge(m);
		if (!ret)
			ret = kick(m);
		if (ret) {
			stop_charge(m);
			pr_info("ct07-meter: charge stopped (%d)\n", ret);
		} else {
			schedule_delayed_work(&m->work, HZ);
		}
	}
	mutex_unlock(&m->lock);
}

static ssize_t usb_charge_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct ct07_meter *m = dev_get_drvdata(dev);
	bool on;
	int ret = kstrtobool(buf, &on);

	if (ret)
		return ret;
	mutex_lock(&m->lock);
	if (!on) {
		stop_charge(m);
	} else if (!m->charging) {
		ret = start_charge(m);
		if (ret) {
			stop_charge(m);
		} else {
			m->charging = true;
			m->until = jiffies + 120 * HZ;
			mod_delayed_work(system_wq, &m->work, HZ);
		}
	}
	mutex_unlock(&m->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_WO(usb_charge);

static ssize_t readings_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct ct07_meter *m = dev_get_drvdata(dev);
	int b, u, t, d, ret;
	unsigned int c, cv, ctrl, wdt;

	mutex_lock(&m->lock);
	ret = sample(m, &b, &u, &t, &d);
	if (!ret)
		ret = regmap_read(m->map, MT6328_CHR_CON0, &c);
	if (!ret)
		ret = regmap_read(m->map, MT6328_CHR_CON25, &cv);
	if (!ret)
		ret = regmap_read(m->map, MT6328_CHR_CON2, &ctrl);
	if (!ret)
		ret = regmap_read(m->map, MT6328_CHR_CON13, &wdt);
	mutex_unlock(&m->lock);
	return ret ? ret : sysfs_emit(buf, "bat_uv=%d usb_uv=%d temp_dC=%d sense_delta_uv=%d chr0=%#x mode=%#x ctrl=%#x wdt=%#x\n",
				     b, u, t, d, c, cv, ctrl, wdt);
}
static DEVICE_ATTR_RO(readings);

static void meter_stop(void *data)
{
	struct ct07_meter *m = data;

	mutex_lock(&m->lock);
	stop_charge(m);
	mutex_unlock(&m->lock);
	cancel_delayed_work_sync(&m->work);
}

static void meter_shutdown(struct platform_device *pdev)
{
	meter_stop(platform_get_drvdata(pdev));
}

static int ct07_get(struct power_supply *psy, enum power_supply_property prop,
		    union power_supply_propval *val)
{
	struct ct07_meter *m = power_supply_get_drvdata(psy);
	unsigned int v;
	int ret, x;

	mutex_lock(&m->lock);
	switch (prop) {
	case POWER_SUPPLY_PROP_STATUS:
	case POWER_SUPPLY_PROP_ONLINE:
		ret = regmap_read(m->map, MT6328_CHR_CON0, &v);
		if (!ret) {
			val->intval = !!(v & BIT(5));
			if (prop == POWER_SUPPLY_PROP_STATUS)
				val->intval = !(v & BIT(5)) ? POWER_SUPPLY_STATUS_DISCHARGING :
					(m->charging && (v & 0x18) == 0x18 ?
					 POWER_SUPPLY_STATUS_CHARGING : POWER_SUPPLY_STATUS_NOT_CHARGING);
		}
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		if (psy->desc->type == POWER_SUPPLY_TYPE_USB) {
			ret = adc_read(m, 2, &x);
			if (!ret)
				val->intval = x * 369 / 39;
		} else {
			ret = adc_read(m, 0, &val->intval);
		}
		break;
	case POWER_SUPPLY_PROP_TEMP:
		ret = adc_read(m, 3, &x);
		if (!ret) {
			val->intval = temperature(x);
			if (val->intval == -1000)
				ret = -ENODATA;
		}
		break;
	default:
		ret = -EINVAL;
	}
	mutex_unlock(&m->lock);
	return ret;
}

static const enum power_supply_property bat_props[] = { POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_PROP_TEMP, POWER_SUPPLY_PROP_VOLTAGE_NOW };
static const enum power_supply_property usb_props[] = { POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_ONLINE };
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

static struct attribute *meter_attrs[] = {
	&dev_attr_readings.attr, &dev_attr_usb_charge.attr, NULL
};
static const struct attribute_group meter_group = { .attrs = meter_attrs };

static int ct07_meter_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mt6397_chip *chip = dev_get_drvdata(dev->parent);
	struct power_supply_config cfg = {};
	struct ct07_meter *m;
	struct rtc_device *rtc;
	int i, ret;

	if (!of_machine_is_compatible("ctyon,ct07"))
		return -ENODEV;
	m = devm_kzalloc(dev, sizeof(*m), GFP_KERNEL);
	if (!m)
		return -ENOMEM;
	m->map = chip->regmap;
	mutex_init(&m->lock);
	platform_set_drvdata(pdev, m);
	INIT_DELAYED_WORK(&m->work, monitor);
	ret = regmap_set_bits(m->map, MT6328_CHR_CON7, 5);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, meter_stop, m);
	if (ret)
		return ret;
	ret = devm_device_add_group(dev, &meter_group);
	if (ret)
		return ret;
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
	.shutdown = meter_shutdown,
};
module_platform_driver(ct07_meter_driver);
MODULE_LICENSE("GPL");
