// SPDX-License-Identifier: GPL-2.0-or-later
//
// ct07-keypad: multi-tap T9 keypad input for the Ctyon CT07 console.
//
// The MT6737T keypad (mtk-kpd) reports a 12-key phone pad (KEY_1..KEY_0,
// KEY_NUMERIC_POUND, KEY_SWITCHVIDEOMODE as '*'), a d-pad with KEY_OK, two
// soft keys (KEY_LEFTALT / KEY_RIGHTALT), send/end keys and volume keys.
// This daemon grabs that evdev device and feeds the active Linux console
// (/dev/tty1 on the 240x320 fbdev framebuffer) through TIOCSTI:
//
//   digits 2-9    multi-tap letters (pause 700 ms or next key commits)
//   digit 1       multi-tap punctuation: . , ? ! - _ @ : /
//   digit 0       space (letter modes) / 0 (123 mode)
//   *             cycle mode: abc -> ABC -> абв -> АБВ -> 123
//   # / right soft  backspace (cancels a pending multi-tap char first)
//   left soft     Tab
//   OK / green    Enter
//   red (power)   Ctrl+C
//   d-pad         cursor keys
//
// Cyrillic is injected as UTF-8; the init script loads a console font with
// Cyrillic glyphs (LatGrkCyr-8x16).

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#ifndef TIOCSTI
#define TIOCSTI 0x5412
#endif
#ifndef KEY_OK
#define KEY_OK 0x160
#endif
#ifndef KEY_NUMERIC_POUND
#define KEY_NUMERIC_POUND 0x20b
#endif

#ifndef TTY_PATH
#define TTY_PATH "/dev/tty1"
#endif
#ifndef KEYPAD_NAME
#define KEYPAD_NAME "mtk-kpd"
#endif
#define MULTITAP_MS 360

/* Kernel keycodes the CT07 keypad matrix emits (see the board DTS). */
#define KPD_STAR 227  /* KEY_SWITCHVIDEOMODE */
#define KPD_POUND KEY_NUMERIC_POUND
#define KPD_SOFT_L KEY_LEFTALT
#define KPD_SOFT_R KEY_RIGHTALT
#define KPD_OK KEY_OK
#define KPD_SEND 231

enum {
	M_LAT = 0,
	M_LAT_UP,
	M_RU,
	M_RU_UP,
	M_NUM,
	M_COUNT,
};

static const char *const t9_lat[10][12] = {
	[0] = { " ", NULL },
	[1] = { ".", ",", "?", "!", "-", "_", "@", ":", "/", NULL },
	[2] = { "a", "b", "c", NULL },
	[3] = { "d", "e", "f", NULL },
	[4] = { "g", "h", "i", NULL },
	[5] = { "j", "k", "l", NULL },
	[6] = { "m", "n", "o", NULL },
	[7] = { "p", "q", "r", "s", NULL },
	[8] = { "t", "u", "v", NULL },
	[9] = { "w", "x", "y", "z", NULL },
};

static const char *const t9_ru[10][12] = {
	[0] = { " ", NULL },
	[1] = { ".", ",", "?", "!", "-", "_", "@", ":", "/", NULL },
	[2] = { "а", "б", "в", "г", NULL },
	[3] = { "д", "е", "ж", "з", NULL },
	[4] = { "и", "й", "к", "л", NULL },
	[5] = { "м", "н", "о", "п", NULL },
	[6] = { "р", "с", "т", "у", NULL },
	[7] = { "ф", "х", "ц", "ч", NULL },
	[8] = { "ш", "щ", "ъ", "ы", NULL },
	[9] = { "ь", "э", "ю", "я", NULL },
};

static volatile sig_atomic_t g_stop;
static int g_tty = -1;
static int g_mode = M_LAT;
static int g_pend_digit = -1;
static int g_pend_idx;
static const char *g_pend_char;
static uint64_t g_pend_deadline;

static uint64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void on_signal(int sig)
{
	(void)sig;
	g_stop = 1;
}

static void klog_mode(void)
{
	static const char *const names[M_COUNT] = { "abc", "ABC", "абв", "АБВ", "123" };
	int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	char buf[64];
	int n;

	if (fd < 0)
		return;
	n = snprintf(buf, sizeof(buf), "ct07-keypad: mode %s\n", names[g_mode]);
	if (write(fd, buf, (size_t)n) < 0) {
		/* kmsg is optional */
	}
	close(fd);
}

static void tty_inject(const char *s, size_t len)
{
	size_t i;

	if (g_tty < 0)
		return;
	for (i = 0; i < len; i++) {
		char c = s[i];

		while (ioctl(g_tty, TIOCSTI, &c) < 0) {
			if (errno == EINTR && !g_stop)
				continue;
			return;
		}
	}
}

static void tty_puts(const char *s)
{
	tty_inject(s, strlen(s));
}

/* UTF-8 helpers for upper-casing Latin and Cyrillic multi-tap chars. */
static size_t utf8_encode(uint32_t cp, char *out)
{
	if (cp < 0x80) {
		out[0] = (char)cp;
		return 1;
	}
	if (cp < 0x800) {
		out[0] = (char)(0xc0 | (cp >> 6));
		out[1] = (char)(0x80 | (cp & 0x3f));
		return 2;
	}
	out[0] = (char)(0xe0 | (cp >> 12));
	out[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
	out[2] = (char)(0x80 | (cp & 0x3f));
	return 3;
}

static uint32_t utf8_decode(const char *s, size_t *len)
{
	const unsigned char *u = (const unsigned char *)s;

	if (u[0] < 0x80) {
		*len = 1;
		return u[0];
	}
	if ((u[0] & 0xe0) == 0xc0) {
		*len = 2;
		return ((uint32_t)(u[0] & 0x1f) << 6) | (u[1] & 0x3f);
	}
	*len = 3;
	return ((uint32_t)(u[0] & 0x0f) << 12) |
	       ((uint32_t)(u[1] & 0x3f) << 6) | (u[2] & 0x3f);
}

static void emit_char(const char *ch)
{
	char buf[4];
	size_t len;

	if (g_mode == M_LAT_UP || g_mode == M_RU_UP) {
		size_t in_len;
		uint32_t cp = utf8_decode(ch, &in_len);

		if (cp >= 'a' && cp <= 'z')
			cp -= 0x20;
		else if (cp >= 0x0430 && cp <= 0x044f)
			cp -= 0x20;
		len = utf8_encode(cp, buf);
		tty_inject(buf, len);
		return;
	}
	tty_puts(ch);
}

static void cancel_pending(void)
{
	g_pend_digit = -1;
	g_pend_char = NULL;
	g_pend_deadline = 0;
}

static void commit_pending(void)
{
	if (g_pend_char)
		emit_char(g_pend_char);
	cancel_pending();
}

static void backspace_press(void)
{
	if (g_pend_digit >= 0) {
		cancel_pending();
		return;
	}
	tty_puts("\x7f");
}

static void digit_press(int digit)
{
	const char *const *list;
	uint64_t now = now_ms();

	if (g_mode == M_NUM) {
		char c = (char)('0' + digit);

		commit_pending();
		tty_inject(&c, 1);
		return;
	}

	list = (g_mode == M_RU || g_mode == M_RU_UP) ? t9_ru[digit] : t9_lat[digit];

	if (g_pend_digit == digit && now < g_pend_deadline) {
		if (list[g_pend_idx + 1]) {
			g_pend_idx++;
			g_pend_char = list[g_pend_idx];
		} else {
			g_pend_idx = 0;
			g_pend_char = list[0];
		}
		g_pend_deadline = now + MULTITAP_MS;
		return;
	}

	commit_pending();
	if (!list[0])
		return;
	g_pend_digit = digit;
	g_pend_idx = 0;
	g_pend_char = list[0];
	g_pend_deadline = now + MULTITAP_MS;
}

static uint64_t handle_key(uint32_t code)
{
	switch (code) {
	case KEY_1: case KEY_2: case KEY_3: case KEY_4: case KEY_5:
	case KEY_6: case KEY_7: case KEY_8: case KEY_9:
		digit_press((int)(code - KEY_1 + 1));
		break;
	case KEY_0:
		commit_pending();
		tty_puts(g_mode == M_NUM ? "0" : " ");
		break;
	case KPD_STAR:
		commit_pending();
		g_mode = (g_mode + 1) % M_COUNT;
		klog_mode();
		break;
	case KPD_POUND:
	case KPD_SOFT_R:
		backspace_press();
		break;
	case KPD_SOFT_L:
		commit_pending();
		tty_puts("\t");
		break;
	case KPD_OK:
	case KPD_SEND:
		commit_pending();
		tty_puts("\r");
		break;
	case KEY_POWER:
		commit_pending();
		tty_puts("\x03");
		break;
	case KEY_UP:
		commit_pending();
		tty_puts("\x1b[A");
		break;
	case KEY_DOWN:
		commit_pending();
		tty_puts("\x1b[B");
		break;
	case KEY_RIGHT:
		if (g_pend_char) {
			commit_pending();
			break;
		}
		tty_puts("\x1b[C");
		break;
	case KEY_LEFT:
		commit_pending();
		tty_puts("\x1b[D");
		break;
	default:
		break;
	}
	return g_pend_deadline;
}

static int open_keypad(void)
{
	int i;

	for (i = 0; i < 32; i++) {
		char path[32];
		char name[256];
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			continue;
		memset(name, 0, sizeof(name));
		if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0) {
			if (!strcmp(name, KEYPAD_NAME)) {
				if (ioctl(fd, EVIOCGRAB, 1) < 0) {
					fprintf(stderr, "ct07-keypad: EVIOCGRAB %s: %s\n",
						path, strerror(errno));
					close(fd);
					return -1;
				}
				fprintf(stderr, "ct07-keypad: grabbed %s (%s)\n", path, name);
				return fd;
			}
		}
		close(fd);
	}
	return -1;
}

static int open_tty(void)
{
	int fd = open(TTY_PATH, O_RDWR | O_NOCTTY | O_CLOEXEC);

	if (fd < 0)
		fprintf(stderr, "ct07-keypad: open %s: %s\n", TTY_PATH, strerror(errno));
	return fd;
}

int main(void)
{
	struct sigaction sa;
	int kpd = -1;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);

	while (!g_stop && g_tty < 0) {
		g_tty = open_tty();
		if (g_tty < 0)
			sleep(1);
	}

	while (!g_stop) {
		struct pollfd pfd;
		int timeout = -1;
		int r;

		if (kpd < 0) {
			kpd = open_keypad();
			if (kpd < 0) {
				sleep(1);
				continue;
			}
		}

		if (g_pend_char) {
			uint64_t now = now_ms();

			timeout = g_pend_deadline > now ?
				  (int)(g_pend_deadline - now) : 0;
		}

		pfd.fd = kpd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		r = poll(&pfd, 1, timeout);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (r == 0) {
			commit_pending();
			continue;
		}
		if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
			close(kpd);
			kpd = -1;
			continue;
		}
		if (pfd.revents & POLLIN) {
			struct input_event evs[16];
			ssize_t n = read(kpd, evs, sizeof(evs));
			size_t i;

			if (n <= 0) {
				if (n < 0 && (errno == EAGAIN || errno == EINTR))
					continue;
				close(kpd);
				kpd = -1;
				continue;
			}
			for (i = 0; i < (size_t)n / sizeof(evs[0]); i++) {
				if (evs[i].type == EV_KEY && evs[i].value == 1)
					handle_key(evs[i].code);
			}
		}
	}

	if (kpd >= 0)
		close(kpd);
	if (g_tty >= 0)
		close(g_tty);
	return 0;
}
