// SPDX-License-Identifier: GPL-2.0-only
/* CT07 v3 arm64, vendor kd_sensorlist ABI. Never start a capture. */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <string.h>

int main(int argc, char **argv)
{
	struct utsname uts;
	uint32_t slots[2] = { 1u << 16, 0 };
	uint32_t current = 1;
	uint32_t mclk[2] = { 1, 1 }; /* enable 48 MHz source for 24 MHz MCLK */
	int fd, isp, ret = 0;

	if (argc == 2 && !strcmp(argv[1], "sub")) {
		current = 2;
		slots[0] = (2u << 16) | 1;
	} else if (argc != 1) {
		fprintf(stderr, "usage: camera-id [sub]\n");
		return 1;
	}
	if (uname(&uts) || strcmp(uts.release, "3.18.140") ||
	    access("/etc/ct07-root", F_OK)) {
		fprintf(stderr, "Requires CT07 v3 ROOT\n");
		return 1;
	}
	isp = open("/dev/camera-isp", O_RDWR | O_CLOEXEC);
	if (isp < 0) {
		perror("camera-isp");
		return 1;
	}
	fd = open("/dev/kd_camera_hw", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror("kd_camera_hw");
		return 1;
	}
	/* SP0A09 on main or SP0A09S on sub. CHECK_IS_ALIVE powers down on exit. */
	if (ioctl(fd, _IOWR('i', 35, uint32_t[2]), slots)) {
		perror("SET_DRIVER");
		return 1;
	}
	if (ioctl(fd, _IOWR('i', 70, uint32_t), &current)) {
		perror("SET_CURRENT_SENSOR");
		return 1;
	}
	if (ioctl(fd, _IOWR('i', 60, uint32_t[2]), mclk)) {
		perror("SET_MCLK_PLL");
		return 1;
	}
	if (ioctl(fd, _IO('i', 30), 0)) {
		perror("CHECK_IS_ALIVE");
		ret = 1;
	}
	mclk[0] = 0;
	if (ioctl(fd, _IOWR('i', 60, uint32_t[2]), mclk)) {
		perror("MCLK_OFF");
		ret = 1;
	}
	close(fd);
	close(isp);
	if (ret)
		return ret;
	puts("CHECK_IS_ALIVE passed, see /proc/driver/camera_info");
	return 0;
}
