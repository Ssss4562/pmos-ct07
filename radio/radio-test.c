// SPDX-License-Identifier: GPL-2.0-only
/* Non-pairing, no scan, no network registration, no location requests. */
#include <unistd.h>
#include <stdio.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>

int main(int argc, char **argv)
{
	int fd, n;
	unsigned int hw = 0, fw = 0;
	uint8_t buf[512], cmd[] = {1, 1, 16, 0}; /* HCI Read Local Version Information */
	struct pollfd p;
	if (argc != 2) return 2;
	alarm(12);
	if (!strcmp(argv[1], "modem")) {
		fd = open("/dev/ccci_ioctl0", O_RDWR | O_NONBLOCK);
		if (fd < 0 || ioctl(fd, _IOR('C', 1, unsigned int), &hw) < 0) {
			perror("MD1 state"); return 1;
		}
		printf("MD1 state=%u\n", hw);
	} else if (!strcmp(argv[1], "gps")) {
		fd = open("/dev/stpgps", O_RDWR | O_NONBLOCK);
		if (fd < 0 || ioctl(fd, 7, &hw) || ioctl(fd, 8, &fw)) {
			perror("GPS version"); return 1;
		}
		printf("GPS WMT hw=%#x fw=%#x\n", hw, fw);
		if (!hw && !fw) {
			fprintf(stderr, "WMT version callback unavailable, use mnld to verify epochs\n"); return 1;
		}
	} else if (!strcmp(argv[1], "bt")) {
		fd = open("/dev/stpbt", O_RDWR | O_NOCTTY | O_NONBLOCK);
		if (fd < 0 || write(fd, cmd, sizeof(cmd)) != sizeof(cmd)) {
			perror("BT HCI request"); return 1;
		}
		p = (struct pollfd){.fd=fd,.events=POLLIN};
		n = 0;
		while (n < sizeof(buf)) {
			if (poll(&p, 1, 1500) <= 0) {
				fprintf(stderr, "HCI timeout\n"); return 1;
			}
			int r = read(fd, buf + n, sizeof(buf) - n);
			if (r <= 0) return 1;
			n += r;
			while (n >= 3 && buf[0] == 4 && buf[1] == 0xff && n >= 3 + buf[2]) {
				int skip = 3 + buf[2];
				memmove(buf, buf + skip, n - skip);
				n -= skip;
			}
			if (n >= 3 && n >= 3 + buf[2]) break;
		}
		if (n < 15 || buf[0] != 4 || buf[1] != 14 || buf[2] != 12 ||
		    buf[4] != 1 || buf[5] != 16 || buf[6] != 0) {
			fprintf(stderr, "unexpected HCI event, size=%d\n", n); return 1;
		}
		printf("HCI version=%u revision=%04x manufacturer=%04x\n",
		       buf[7], buf[8] | buf[9]<<8, buf[11] | buf[12]<<8);
	} else return 2;
	return close(fd) != 0;
}
