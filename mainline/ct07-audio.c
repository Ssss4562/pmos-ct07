// SPDX-License-Identifier: GPL-2.0-only
/* CT07 MT6735 DL1/VUL, MT6328 codec and GPIO88 AW8736. Half duplex. */
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <sound/core.h>
#include <sound/pcm.h>

struct codec_step { u16 reg, value, mask; };
#define W(r, v) { r, v, 0xffff }
#define WAIT(t) { 0, t, 0 }
/* Power sequences from mt_soc_audio_v3/mt_soc_codec_63xx.c, fixed 48 kHz. */
static const struct codec_step common[] = {
	{0x028a, 1, 1}, {0x023c, 0, 0x7000}, WAIT(250), {0x0cec, 0, 2}
};
static const struct codec_step speaker[] = {
	W(0x2014, 0x003a), W(0x2020, 6), W(0x201c, 0xc3a1), W(0x2020, 3),
	W(0x2020, 0xb), W(0x2008, 0x1e), W(0x2000, 1), W(0x2038, 0x8330),
	W(0x2002, 0x8300), W(0x2004, 1), W(0x2012, 0),
	W(0xd06, 1), W(0xd08, 0x2b), W(0xd04, 1), W(0xd0c, 0), W(0xd0a, 0),
	{0xce8, 0xa41, 0xfeeb}, {0xce8, 0x2ac1, 0xfeeb}, {0xcea, 0x8000, 0x8000},
	W(0x800, 0), W(0xcdc, 0xe080), {0xce8, 0x2ac0, 0xfeeb},
	W(0xce4, 0x700), W(0xce6, 0x5490), WAIT(50),
	W(0x804, 0xf9f), W(0x806, 0x1f), W(0xcde, 0x480), W(0xcde, 0x1480),
	W(0xcdc, 0xe090), W(0xcde, 0x14a0), WAIT(50), {0xce8, 0x2ac2, 0xfeeb},
	W(0xcdc, 0xe09f), W(0x804, 0x489), WAIT(100), W(0xcdc, 0xf49f),
	W(0xcdc, 0xf4ff), WAIT(50), W(0xcde, 0x1480), W(0xcde, 0x480),
	W(0xcdc, 0xf46f), W(0xce4, 0x300), W(0x804, 0x912)
};
static const struct codec_step mic[] = {
	{0xce8, 4, 4}, W(0xcf4, 0), {0xce8, 0x104, 0x104}, {0xcea, 6, 6},
	W(0xcfa, 0x555), W(0xcf6, 0x800), {0xd00, 0x711, 0xff19},
	{0xd02, 3, 0xf}, {0xcf4, 0x800, 0xf900}, {0xcee, 0x41, 0xc1},
	W(0xcee, 0x541), W(0x2014, 0x5a), W(0x2012, 0), W(0x2000, 1),
	{0x200a, 30, 0x1f}, W(0x200c, 1)
};

struct ct_audio {
	struct clk_bulk_data clk[2];
	struct regulator *supply;
	struct gpio_desc *amp;
	struct regmap *map;
	void __iomem *afe;
	struct timer_list poll;
	struct snd_pcm_substream *stream;
	struct codec_step undo[64];
	unsigned int count, top, period;
	bool capture, running;
	atomic_t opened;
};

static int apply_steps(struct ct_audio *a, const struct codec_step *seq, int n)
{
	unsigned int val;
	int ret;

	while (n--) {
		if (!seq->mask) {
			udelay(seq->value);
		} else {
			if (a->count >= ARRAY_SIZE(a->undo))
				return -EOVERFLOW;
			ret = regmap_read(a->map, seq->reg, &val);
			if (ret)
				return ret;
			a->undo[a->count++] = (struct codec_step){seq->reg, val, seq->mask};
			ret = regmap_update_bits(a->map, seq->reg, seq->mask, seq->value);
			if (ret)
				return ret;
		}
		seq++;
	}
	return 0;
}

static void restore(struct ct_audio *a)
{
	gpiod_set_value(a->amp, 0);
	usleep_range(2000, 3000);
	while (a->count) {
		struct codec_step *s = &a->undo[--a->count];

		regmap_update_bits(a->map, s->reg, s->mask, s->value);
	}
	writel(a->top, a->afe);
	clk_bulk_disable_unprepare(2, a->clk);
	regulator_disable(a->supply);
}

static const struct snd_pcm_hardware ct_hw = {
	.info = SNDRV_PCM_INFO_INTERLEAVED | SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_MMAP_VALID,
	.formats = SNDRV_PCM_FMTBIT_S16_LE,
	.rates = SNDRV_PCM_RATE_48000, .rate_min = 48000, .rate_max = 48000,
	.channels_min = 2, .channels_max = 2,
	.buffer_bytes_max = 65536, .period_bytes_min = 4096, .period_bytes_max = 16384,
	.periods_min = 3, .periods_max = 16,
};

static int ct_open(struct snd_pcm_substream *s)
{
	struct ct_audio *a = snd_pcm_substream_chip(s);
	int ret;

	if (atomic_cmpxchg(&a->opened, 0, 1))
		return -EBUSY;
	s->runtime->hw = ct_hw;
	ret = snd_pcm_hw_constraint_step(s->runtime, 0, SNDRV_PCM_HW_PARAM_PERIOD_BYTES, 64);
	if (ret >= 0)
		ret = snd_pcm_hw_constraint_integer(s->runtime, SNDRV_PCM_HW_PARAM_PERIODS);
	if (ret < 0)
		goto fail;
	a->capture = s->stream == SNDRV_PCM_STREAM_CAPTURE;

	ret = regulator_enable(a->supply);
	if (ret)
		goto fail;
	ret = clk_bulk_prepare_enable(2, a->clk);
	if (ret) {
		regulator_disable(a->supply);
		goto fail;
	}
	a->top = readl(a->afe);
	writel((a->top & ~0x07000044) | 0x4000, a->afe);
	return 0;
fail:
	atomic_set(&a->opened, 0);
	return ret;
}

static int ct_close(struct snd_pcm_substream *s)
{
	struct ct_audio *a = snd_pcm_substream_chip(s);

	WRITE_ONCE(a->running, false);
	timer_delete_sync(&a->poll);
	WRITE_ONCE(a->stream, NULL);
	restore(a);
	atomic_set(&a->opened, 0);
	return 0;
}

static int ct_prepare(struct snd_pcm_substream *s)
{
	struct ct_audio *a = snd_pcm_substream_chip(s);
	void __iomem *b = a->afe;
	u32 addr = s->runtime->dma_addr;
	int ret;

	if (!a->count) {
		ret = apply_steps(a, common, ARRAY_SIZE(common));
		if (!ret)
			ret = a->capture ? apply_steps(a, mic, ARRAY_SIZE(mic)) :
					   apply_steps(a, speaker, ARRAY_SIZE(speaker));
		if (ret) {
			while (a->count) {
				struct codec_step *step = &a->undo[--a->count];

				regmap_update_bits(a->map, step->reg, step->mask, step->value);
			}
			return ret;
		}
	}
	writel(0, b + 0x10);
	writel(0, b + 0xcc);
	writel(0, b + 0x6c);
	writel(addr, b + (a->capture ? 0x80 : 0x40));
	writel(addr + snd_pcm_lib_buffer_bytes(s) - 1, b + (a->capture ? 0x88 : 0x48));
	if (a->capture) {
		writel(10 << 16, b + 0x14);
		writel(BIT(0) | BIT(3), b + 0x2c);
		writel(0, b + 0x120);
		writel(0x03f87201, b + 0x138);
		writel(readl(b + 0x13c) | 0xc00, b + 0x13c);
		writel(0x1e0001, b + 0x114);
	} else {
		writel(10 | (10 << 8), b + 0x14);
		writel(BIT(21), b + 0x24);
		writel(BIT(6), b + 0x28);
		writel(0, b + 0x260);
		writel(0, b + 0x264);
		writel(0x83001803, b + 0x108);
		writel(0xf74f0000, b + 0x10c);
		writel(0xa09, b + 0x34);
	}
	writel(1, b + 0x124);
	pr_info("ct07-alsa: capture=%d bytes=%zu top=%x base=%x end=%x\n",
		a->capture, snd_pcm_lib_buffer_bytes(s), readl(b),
		readl(b + (a->capture ? 0x80 : 0x40)), readl(b + (a->capture ? 0x88 : 0x48)));
	return 0;
}

static snd_pcm_uframes_t ct_pos(struct snd_pcm_substream *s)
{
	struct ct_audio *a = snd_pcm_substream_chip(s);
	u32 pos = readl(a->afe + (a->capture ? 0x8c : 0x44)) - s->runtime->dma_addr;

	return pos >= snd_pcm_lib_buffer_bytes(s) ? 0 : bytes_to_frames(s->runtime, pos);
}

static void ct_poll(struct timer_list *t)
{
	struct ct_audio *a = timer_container_of(a, t, poll);
	struct snd_pcm_substream *s = READ_ONCE(a->stream);
	unsigned int period;

	if (!READ_ONCE(a->running) || !s || !s->runtime || !s->runtime->period_size)
		return;
	period = ct_pos(s) / s->runtime->period_size;
	if (a->period != period) {
		a->period = period;
		snd_pcm_period_elapsed(s);
	}
	if (READ_ONCE(a->running))
		mod_timer(t, jiffies + 1);
}

static int ct_trigger(struct snd_pcm_substream *s, int cmd)
{
	struct ct_audio *a = snd_pcm_substream_chip(s);
	unsigned long flags;
	int i;

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
		WRITE_ONCE(a->stream, s);
		a->period = 0;
		writel(a->capture ? 9 : 3, a->afe + 0x10);
		if (!a->capture) {
			local_irq_save(flags);
			for (i = 0; i < 5; i++) {
				gpiod_set_value(a->amp, !(i & 1));
				udelay(2);
			}
			local_irq_restore(flags);
		}
		WRITE_ONCE(a->running, true);
		mod_timer(&a->poll, jiffies + 1);
		return 0;
	case SNDRV_PCM_TRIGGER_STOP:
	case SNDRV_PCM_TRIGGER_SUSPEND:
		WRITE_ONCE(a->running, false);
		gpiod_set_value(a->amp, 0);
		writel(0, a->afe + 0x10);
		writel(0, a->afe + 0x124);
		writel(0, a->afe + 0x34);
		writel(0, a->afe + 0x114);
		writel(0, a->afe + 0x108);
		return 0;
	default:
		return -EINVAL;
	}
}

static int ct_sync(struct snd_pcm_substream *s)
{
	struct ct_audio *a = snd_pcm_substream_chip(s);

	timer_delete_sync(&a->poll);
	return 0;
}

static const struct snd_pcm_ops ct_ops = {
	.open = ct_open, .close = ct_close, .prepare = ct_prepare, .trigger = ct_trigger,
	.pointer = ct_pos, .sync_stop = ct_sync,
};

static int ct_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct platform_device *wrap;
	struct device_node *np;
	struct snd_card *card;
	struct snd_pcm *pcm;
	struct ct_audio *a;
	int ret;

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	ret = snd_devm_card_new(dev, -1, "CT07", THIS_MODULE, sizeof(*a), &card);
	if (ret)
		return ret;
	a = card->private_data;
	np = of_parse_phandle(dev->of_node, "mediatek,pwrap", 0);
	wrap = of_find_device_by_node(np);
	of_node_put(np);
	if (!wrap)
		return -EPROBE_DEFER;
	a->map = dev_get_regmap(&wrap->dev, NULL);
	put_device(&wrap->dev);
	if (!a->map)
		return -EPROBE_DEFER;
	a->clk[0].id = "bus";
	a->clk[1].id = "audio";
	ret = devm_clk_bulk_get(dev, 2, a->clk);
	if (ret)
		return ret;
	a->supply = devm_regulator_get(dev, "vaud28");
	if (IS_ERR(a->supply))
		return PTR_ERR(a->supply);
	a->amp = devm_gpiod_get(dev, "amp", GPIOD_OUT_LOW);
	if (IS_ERR(a->amp))
		return PTR_ERR(a->amp);
	if (gpiod_cansleep(a->amp))
		return -EINVAL;
	a->afe = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(a->afe))
		return PTR_ERR(a->afe);
	timer_setup(&a->poll, ct_poll, 0);
	strscpy(card->driver, "CT07");
	strscpy(card->shortname, "CT07 Audio");
	strscpy(card->longname, "CT07 MT6735 AFE + MT6328");
	ret = snd_pcm_new(card, "ADDA", 0, 1, 1, &pcm);
	if (ret)
		return ret;
	pcm->private_data = a;
	pcm->info_flags = SNDRV_PCM_INFO_HALF_DUPLEX;
	strscpy(pcm->name, "Speaker / Mic");
	snd_pcm_set_ops(pcm, SNDRV_PCM_STREAM_PLAYBACK, &ct_ops);
	snd_pcm_set_ops(pcm, SNDRV_PCM_STREAM_CAPTURE, &ct_ops);
	ret = snd_pcm_set_managed_buffer_all(pcm, SNDRV_DMA_TYPE_DEV, dev, 65536, 65536);
	return ret ?: snd_card_register(card);
}

static const struct of_device_id ct_dt[] = {
	{ .compatible = "ctyon,ct07-audio" }, {}
};
static struct platform_driver ct_driver = {
	.probe = ct_probe,
	.driver = { .name = "ct07-audio", .of_match_table = ct_dt },
};
module_platform_driver(ct_driver);
MODULE_LICENSE("GPL");
