// SPDX-License-Identifier: GPL-2.0-only
/* Send a single 100 ms pulse on the CT07 ML2 regulator-haptic device. */
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	struct ff_effect effect = { .type = FF_RUMBLE, .id = -1,
		.replay.length = 100, .u.rumble.strong_magnitude = 0x8000 };
	struct input_event play = { .type = EV_FF, .value = 1 };
	char name[80] = {0};
	int fd;

	if (argc != 2)
		return 1;
	fd = open(argv[1], O_RDWR | O_CLOEXEC);
	if (fd < 0 || ioctl(fd, EVIOCGNAME(sizeof(name)-1), name) < 0 ||
	    strcmp(name, "regulator-haptic"))
		return 1;
	if (ioctl(fd, EVIOCSFF, &effect) < 0) {
		perror("EVIOCSFF");
		return 1;
	}
	play.code = effect.id;
	if (write(fd, &play, sizeof(play)) != sizeof(play))
		return 1;
	usleep(250000);
	if (ioctl(fd, EVIOCRMFF, effect.id) < 0)
		return 1;
	close(fd);
	puts("FF_RUMBLE 100 ms submitted");
	return 0;
}
