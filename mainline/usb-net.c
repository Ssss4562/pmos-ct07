// SPDX-License-Identifier: GPL-2.0-only
/* 16-bit length + Ethernet frame. stdin and stdout are one SSH session. */
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static int transfer(int fd, void *p, size_t n, int send)
{
	while (n) {
		ssize_t ret = send ? write(fd, p, n) : read(fd, p, n);
		if (ret < 0 && errno == EINTR)
			continue;
		if (ret <= 0)
			return -1;
		p = (char *)p + ret;
		n -= ret;
	}
	return 0;
}

static int receive_frame(unsigned char *buf)
{
	unsigned char header[2];
	int len;

	if (transfer(0, header, 2, 0))
		return -1;
	len = header[0] * 256 + header[1];
	if (len < 14 || len > 1600 || transfer(0, buf, len, 0))
		return -1;
	return len;
}

static ssize_t send_frame(const void *p, size_t n, void *unused)
{
	unsigned char header[2] = { n >> 8, n };
	if (n > 1600 || transfer(1, header, 2, 1) || transfer(1, (void *)p, n, 1))
		exit(1);
	return n;
}

#ifdef CT07_TAP
#include <fcntl.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#include <sys/ioctl.h>

int main(void)
{
	struct ifreq ifr = { .ifr_name = "ct07tap", .ifr_flags = IFF_TAP | IFF_NO_PI | IFF_TUN_EXCL };
	int tap = open("/dev/net/tun", O_RDWR | O_CLOEXEC);
	struct pollfd fds[2] = {{0, POLLIN, 0}, {tap, POLLIN, 0}};
	unsigned char buf[1600];

	if (tap < 0 || ioctl(tap, TUNSETIFF, &ifr) < 0) {
		perror("ct07tap");
		return 1;
	}
	while (poll(fds, 2, -1) > 0) {
		if (fds[0].revents) {
			int len = receive_frame(buf);
			if (len < 0 || write(tap, buf, len) != len)
				break;
		}
		if (fds[1].revents) {
			int len = read(tap, buf, sizeof(buf));
			if (len < 14)
				break;
			send_frame(buf, len, NULL);
		}
	}
	return 0;
}
#else
#include <arpa/inet.h>
#include <libslirp.h>
#include <time.h>
#include <sys/socket.h>

static struct pollfd fds[4096];
static int nfds;

static int add_fd(int fd, int events, void *unused)
{
	if (nfds == 4096)
		exit(1);
	fds[nfds] = (struct pollfd){ .fd = fd,
		.events = ((events & SLIRP_POLL_IN) ? POLLIN : 0) |
			  ((events & SLIRP_POLL_OUT) ? POLLOUT : 0) |
			  ((events & SLIRP_POLL_PRI) ? POLLPRI : 0) };
	return nfds++;
}

static int revents(int i, void *unused)
{
	short r = fds[i].revents;
	return ((r & POLLIN) ? SLIRP_POLL_IN : 0) |
	       ((r & POLLOUT) ? SLIRP_POLL_OUT : 0) |
	       ((r & POLLPRI) ? SLIRP_POLL_PRI : 0) |
	       ((r & POLLERR) ? SLIRP_POLL_ERR : 0) |
	       ((r & POLLHUP) ? SLIRP_POLL_HUP : 0);
}

static int64_t now(void *unused)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static void notify(void *unused) {}
static void reg_fd(int fd, void *unused) {}
static void guest_error(const char *msg, void *unused) { fprintf(stderr, "%s\n", msg); }

int main(int argc, char **argv)
{
	SlirpConfig cfg = { .version = 6, .in_enabled = true, .disable_dhcp = true,
		.disable_host_loopback = true };
	SlirpCb cb = { .send_packet = send_frame, .clock_get_ns = now, .notify = notify,
		.guest_error = guest_error, .register_poll_socket = reg_fd,
		.unregister_poll_socket = reg_fd };
	unsigned char buf[1600];
	int pair[2];

	if (argc < 2 || socketpair(AF_UNIX, SOCK_STREAM, 0, pair))
		return 1;
	pid_t child = fork();
	if (child < 0)
		return 1;
	if (!child) {
		close(pair[0]);
		dup2(pair[1], 0);
		dup2(pair[1], 1);
		close(pair[1]);
		execvp(argv[1], argv + 1);
		_exit(127);
	}
	close(pair[1]);
	dup2(pair[0], 0);
	dup2(pair[0], 1);
	close(pair[0]);
	inet_pton(AF_INET, "10.77.0.0", &cfg.vnetwork);
	inet_pton(AF_INET, "255.255.255.0", &cfg.vnetmask);
	inet_pton(AF_INET, "10.77.0.2", &cfg.vhost);
	inet_pton(AF_INET, "10.77.0.3", &cfg.vnameserver);
	Slirp *s = slirp_new(&cfg, &cb, NULL);
	if (!s)
		return 1;
	for (;;) {
		uint32_t ms = 1000;
		nfds = 0;
		add_fd(0, SLIRP_POLL_IN, NULL);
		slirp_pollfds_fill_socket(s, &ms, add_fd, NULL);
		int n = poll(fds, nfds, ms);
		if (n < 0 && errno == EINTR)
			continue;
		slirp_pollfds_poll(s, n < 0, revents, NULL);
		if (n < 0)
			break;
		if (fds[0].revents) {
			int len = receive_frame(buf);
			if (len < 0)
				break;
			slirp_input(s, buf, len);
		}
	}
	slirp_cleanup(s);
	return 0;
}
#endif
