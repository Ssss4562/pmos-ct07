// SPDX-License-Identifier: GPL-2.0-only
/* CT07 v3 receive-only BLE test. Count reports, never output peer data. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int fd;
static unsigned char buf[4096];
static size_t used;
static unsigned reports;

static int64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int events(unsigned op, int timeout)
{
	struct pollfd p = {fd, POLLIN, 0};
	int64_t end = now_ms() + timeout;
	for (;;) {
		while (used >= 3) {
			if (buf[0] != 4) return -1;
			size_t n = 3 + buf[2];
			if (used < n) break;
			int done = op && buf[1] == 14 && n >= 7 && (buf[4] | (buf[5]<<8)) == op;
			int status = done ? buf[6] : 0;
			if (buf[1] == 0x3e && n >= 5 && buf[3] == 2) reports += buf[4];
			memmove(buf, buf + n, used - n);
			used -= n;
			if (done) return status;
		}
		int ms = end - now_ms();
		if (ms <= 0) return op ? -1 : 0;
		int rc = poll(&p, 1, ms);
		if (!rc) return op ? -1 : 0;
		if (rc < 0) return -1;
		ssize_t n = read(fd, buf + used, sizeof(buf) - used);
		if (n < 0 && errno == EAGAIN) continue;
		if (n <= 0) return -1;
		used += n;
	}
}

static int send_cmd(unsigned op, const uint8_t *args, size_t len)
{
	uint8_t cmd[16] = {1, op & 255, op >> 8, len};
	if (len > sizeof(cmd)-4) return -1;
	if (len) memcpy(cmd+4, args, len);
	if (write(fd, cmd, len+4) != (ssize_t)(len+4)) return -1;
	int ret = events(op, 1400);
	if (ret) fprintf(stderr, "HCI %04x status=%d\n", op, ret);
	return ret;
}

int main(void)
{
	const uint8_t mask[] = {0xff,0xff,0xfb,0xff,7,0xf8,0xbf,0x3d};
	const uint8_t le[] = {2,0,0,0,0,0,0,0};
	const uint8_t passive[] = {0, 0x60,0, 0x30,0, 0,0};
	const uint8_t on[] = {1,0}, off[] = {0,0};
	int ret = 1;

	alarm(18);
	fd = open("/dev/stpbt", O_RDWR | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
	if (fd < 0) { perror("stpbt"); return 1; }
	if (!send_cmd(0x0c03, NULL, 0) &&
	    !send_cmd(0x0c01, mask, sizeof(mask)) &&
	    !send_cmd(0x2001, le, sizeof(le)) &&
	    !send_cmd(0x200b, passive, sizeof(passive))) {
		if (!send_cmd(0x200c, on, 2)) ret = events(0, 5000);
		if (send_cmd(0x200c, off, 2)) ret = 1;
	}
	close(fd);
	if (!ret) printf("BLE passive RX: %u reports in 5 s\n", reports);
	return ret != 0;
}
