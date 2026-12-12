#include "carrier.h"

static speed_t baud_speed(int baud) {
	switch (baud) {
	case 300: return B300;
	case 1200: return B1200;
	case 2400: return B2400;
	case 4800: return B4800;
	case 9600: return B9600;
	case 19200: return B19200;
	case 38400: return B38400;
	case 57600: return B57600;
	case 115200: return B115200;
	default: return B9600;
	}
}

int open_port(const char *path, int baud) {
	int fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK);
	struct termios t;
	if (fd < 0)
		return -1;
	if (tcgetattr(fd, &t) != 0) {
		close(fd);
		return -1;
	}
	cfmakeraw(&t);
	cfsetispeed(&t, baud_speed(baud));
	cfsetospeed(&t, baud_speed(baud));
	t.c_cflag = CS8 | CREAD | CLOCAL | (tcflag_t)baud_speed(baud);
	t.c_iflag = 0;
	t.c_oflag = 0;
	t.c_lflag = 0;
	t.c_cc[VMIN] = 0;
	t.c_cc[VTIME] = 0;
	if (tcsetattr(fd, TCSANOW, &t) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

int open_pty(char *slave, size_t slen, int baud) {
	int m = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
	char *name;
	int s;
	struct termios t;
	if (m < 0)
		return -1;
	if (grantpt(m) != 0 || unlockpt(m) != 0) {
		close(m);
		return -1;
	}
	name = ptsname(m);
	if (!name || strlen(name) >= slen) {
		close(m);
		return -1;
	}
	snprintf(slave, slen, "%s", name);
	s = open(slave, O_RDWR | O_NOCTTY);
	if (s >= 0) {
		if (tcgetattr(s, &t) == 0) {
			cfmakeraw(&t);
			cfsetispeed(&t, baud_speed(baud));
			cfsetospeed(&t, baud_speed(baud));
			tcsetattr(s, TCSANOW, &t);
		}
		close(s);
	}
	return m;
}
