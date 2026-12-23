#include "carrier.h"

struct q {
	unsigned char b[65536];
	int n;
};

static int qadd(struct q *q, const unsigned char *p, int n) {
	if (n <= 0)
		return 0;
	if (q->n + n > (int)sizeof q->b)
		return -1;
	memcpy(q->b + q->n, p, (size_t)n);
	q->n += n;
	return 0;
}

static int qflush(int fd, struct q *q) {
	while (q->n > 0) {
		ssize_t w = write(fd, q->b, (size_t)q->n);
		if (w < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				return 0;
			return -1;
		}
		if (w == 0)
			return -1;
		memmove(q->b, q->b + w, (size_t)(q->n - (int)w));
		q->n -= (int)w;
	}
	return 0;
}

static int write_str(int fd, const char *s) {
	size_t n = strlen(s);
	while (n) {
		ssize_t w = write(fd, s, n);
		if (w < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				struct pollfd p = {.fd = fd, .events = POLLOUT};
				if (poll(&p, 1, 50) < 0)
					return -1;
				continue;
			}
			return -1;
		}
		s += w;
		n -= (size_t)w;
	}
	return 0;
}

static int phone_ok(const struct cfg *c, const char *cmd) {
	const char *p;
	if (!strcmp(c->phone, "any"))
		return 1;
	p = cmd + 2;
	while (*p && !isdigit((unsigned char)*p))
		p++;
	return !strcmp(p, c->phone);
}

struct run {
	struct cfg *cfg;
	int port;
	int master;
	pid_t ppp;
	int phase;
	int test;
	int connected;
	char line[256];
	int linelen;
	struct q to_port;
	struct q to_ppp;
	int nat_on;
	int up_noted;
	time_t ppp_started;
	char slave[64];
};

static void nat_bg(struct cfg *c);

static void end_ppp(struct run *r, int hangup) {
	if (r->ppp > 0) {
		kill(r->ppp, SIGTERM);
		waitpid(r->ppp, NULL, 0);
		r->ppp = 0;
	}
	if (r->master >= 0) {
		close(r->master);
		r->master = -1;
	}
	r->phase = 0;
	r->linelen = 0;
	r->to_ppp.n = 0;
	if (r->nat_on) {
		rules_clear(r->cfg);
		r->nat_on = 0;
	}
	if (hangup && r->port >= 0)
		write_str(r->port, "\r\nNO CARRIER\r\n");
	write_state(r->cfg, "idle");
	note("call ended");
}

static void begin_ppp(struct run *r) {
	char msg[80];
	char banner[64];
	snprintf(banner, sizeof banner, "CONNECT %d\r\n", r->cfg->baud);
	if (write_str(r->port, banner) != 0)
		note("write failed");
	note("TX CONNECT");
	if (r->test) {
		r->connected = 1;
		return;
	}
	r->master = open_pty(r->slave, sizeof r->slave, r->cfg->baud);
	if (r->master < 0) {
		note("pty failed");
		write_str(r->port, "\r\nNO CARRIER\r\n");
		return;
	}
	r->ppp = start_ppp(r->cfg, r->slave, r->port, r->master);
	if (r->ppp < 0) {
		note("pppd failed");
		close(r->master);
		r->master = -1;
		write_str(r->port, "\r\nNO CARRIER\r\n");
		return;
	}
	r->phase = 1;
	r->ppp_started = time(NULL);
	snprintf(msg, sizeof msg, "ppp %d", (int)r->ppp);
	note(msg);
	write_state(r->cfg, "dial");
	if (!r->test)
		nat_bg(r->cfg);
	r->nat_on = 1;
	if (!r->test)
		sound_on_connect(r->cfg);
}

static void nat_bg(struct cfg *c) {
	pid_t mid = fork();
	if (mid < 0)
		return;
	if (mid == 0) {
		pid_t worker = fork();
		if (worker == 0) {
			if (nat_apply(c, c->peer_ip) != 0)
				note("internet sharing failed");
			_exit(0);
		}
		_exit(0);
	}
	waitpid(mid, NULL, 0);
}

static void on_at(struct run *r) {
	char *s = r->line;
	int i;
	for (i = 0; s[i]; i++)
		s[i] = (char)toupper((unsigned char)s[i]);
	if (strncmp(s, "AT", 2) != 0)
		return;
	if (s[2] == 'D') {
		if (!phone_ok(r->cfg, s)) {
			write_str(r->port, "NO ANSWER\r\n");
			note("rejected dial");
			return;
		}
		begin_ppp(r);
		return;
	}
	if (write_str(r->port, "OK\r\n") != 0)
		note("write failed");
	else if (r->cfg->debug) {
		char msg[96];
		snprintf(msg, sizeof msg, "TX OK for %.64s", s);
		note(msg);
	}
}

static void on_port_bytes(struct run *r, const unsigned char *buf, int n) {
	int i;
	if (r->phase) {
		if (qadd(&r->to_ppp, buf, n) < 0)
			end_ppp(r, 1);
		return;
	}
	for (i = 0; i < n; i++) {
		unsigned char c = buf[i];
		if (c == '\n' && r->linelen == 0)
			continue;
		if (c == '\r' || c == '\n') {
			r->line[r->linelen] = 0;
			if (r->linelen)
				on_at(r);
			r->linelen = 0;
		} else if (r->linelen < (int)sizeof r->line - 1) {
			r->line[r->linelen++] = (char)c;
		}
	}
}

int serve(struct cfg *c, int port, int test) {
	struct run r;
	char pidpath[512];
	FILE *pf;
	memset(&r, 0, sizeof r);
	r.cfg = c;
	r.port = port;
	r.master = -1;
	r.test = test;
	if (!test) {
		note_path(c, "carrier.pid", pidpath, sizeof pidpath);
		pf = fopen(pidpath, "w");
		if (pf) {
			fprintf(pf, "%d\n", (int)getpid());
			fclose(pf);
		}
		write_state(c, "idle");
		note("waiting for a call");
	}
	while (!g_stop && !(test && r.connected)) {
		struct pollfd fds[2];
		int nf = 0;
		unsigned char tmp[512];
		ssize_t n;
		if (qflush(r.port, &r.to_port) < 0)
			note("write failed");
		if (r.master >= 0 && qflush(r.master, &r.to_ppp) < 0)
			note("write failed");
		fds[nf].fd = r.port;
		fds[nf].events = POLLIN;
		nf++;
		if (r.master >= 0) {
			fds[nf].fd = r.master;
			fds[nf].events = POLLIN;
			nf++;
		}
		if (poll(fds, (nfds_t)nf, test ? 200 : 50) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		n = read(r.port, tmp, sizeof tmp);
		if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
			note("serial read failed");
			break;
		}
		if (n > 0)
			on_port_bytes(&r, tmp, (int)n);
		if (r.ppp > 0) {
			int st = 0;
			pid_t w = waitpid(r.ppp, &st, WNOHANG);
			if (w == r.ppp) {
				char msg[64];
				snprintf(msg, sizeof msg, "ppp exit %d", st);
				note(msg);
				r.ppp = 0;
				end_ppp(&r, 1);
				if (!c->persist)
					break;
			} else if (c->max_minutes > 0 && time(NULL) - r.ppp_started > c->max_minutes * 60) {
				note("max call time reached");
				end_ppp(&r, 1);
				if (!c->persist)
					break;
			} else if (!r.up_noted) {
				char peer[32];
				if (peer_of_ppp(peer, sizeof peer) == 0) {
					r.up_noted = 1;
					write_state(c, "up");
					note("link is up");
				}
			}
		}
		if (r.phase && r.master >= 0) {
			n = read(r.master, tmp, sizeof tmp);
			if (n > 0 && qadd(&r.to_port, tmp, (int)n) < 0)
				end_ppp(&r, 1);
		}
		if (test && time(NULL) > r.ppp_started + 3 && r.ppp_started)
			break;
	}
	if (r.phase || r.ppp > 0)
		end_ppp(&r, 1);
	else
		rules_clear(c);
	if (!test) {
		write_state(c, "stopped");
		unlink(pidpath);
	}
	return r.connected || !test ? 0 : 1;
}

int self_test(struct cfg *c) {
	int m, s, status = 1;
	if (sound_check() != 0) {
		fprintf(stderr, "sound check failed\n");
		return 1;
	}
	if (access("/usr/bin/ffmpeg", X_OK) == 0) {
		const char *clip = "/tmp/carrier-sound-selftest.mp3";
		struct stat first, second;
		unlink(clip);
		if (sound_deliver(clip) != 0 || stat(clip, &first) != 0 || first.st_size < 500) {
			fprintf(stderr, "sound file failed\n");
			unlink(clip);
			return 1;
		}
		if (sound_deliver(clip) != 0 || stat(clip, &second) != 0 || second.st_size <= first.st_size) {
			fprintf(stderr, "sound append failed\n");
			unlink(clip);
			return 1;
		}
		unlink(clip);
	}
	printf("sound check passed\n");
	char slave[64];
	pid_t kid;
	m = open_pty(slave, sizeof slave, 9600);
	if (m < 0) {
		fprintf(stderr, "carrier: pty failed\n");
		return 1;
	}
	s = open(slave, O_RDWR | O_NOCTTY);
	if (s < 0) {
		close(m);
		return 1;
	}
	kid = fork();
	if (kid < 0) {
		close(m);
		close(s);
		return 1;
	}
	if (kid == 0) {
		char buf[256];
		int got = 0;
		close(m);
		if (write(s, "AT\r", 3) != 3)
			_exit(2);
		for (;;) {
			struct pollfd p = {.fd = s, .events = POLLIN};
			ssize_t n;
			if (poll(&p, 1, 1000) <= 0)
				_exit(3);
			n = read(s, buf + got, sizeof buf - 1 - (size_t)got);
			if (n <= 0)
				_exit(4);
			got += (int)n;
			buf[got] = 0;
			if (strstr(buf, "OK"))
				break;
		}
		got = 0;
		if (write(s, "ATDT1\r", 6) != 6)
			_exit(5);
		for (;;) {
			struct pollfd p = {.fd = s, .events = POLLIN};
			ssize_t n;
			if (poll(&p, 1, 1000) <= 0)
				_exit(6);
			n = read(s, buf + got, sizeof buf - 1 - (size_t)got);
			if (n <= 0)
				_exit(7);
			got += (int)n;
			buf[got] = 0;
			if (strstr(buf, "CONNECT"))
				_exit(0);
		}
	}
	close(s);
	{
		struct run r;
		time_t deadline = time(NULL) + 3;
		memset(&r, 0, sizeof r);
		r.cfg = c;
		r.port = m;
		r.master = -1;
		r.test = 1;
		r.ppp_started = time(NULL);
		while (!r.connected && time(NULL) < deadline) {
			struct pollfd p = {.fd = m, .events = POLLIN};
			unsigned char tmp[256];
			ssize_t n;
			poll(&p, 1, 200);
			n = read(m, tmp, sizeof tmp);
			if (n > 0)
				on_port_bytes(&r, tmp, (int)n);
			qflush(m, &r.to_port);
		}
		deadline = time(NULL) + 2;
		while (time(NULL) < deadline) {
			pid_t w = waitpid(kid, &status, WNOHANG);
			if (w == kid)
				break;
			poll(&(struct pollfd){.fd = m, .events = POLLIN}, 1, 50);
		}
		close(m);
		if (waitpid(kid, &status, WNOHANG) == 0) {
			kill(kid, SIGTERM);
			waitpid(kid, &status, 0);
		}
		if (r.connected && WIFEXITED(status) && WEXITSTATUS(status) == 0) {
			printf("self-test passed\n");
			return 0;
		}
		fprintf(stderr, "self-test failed (status %d connected %d)\n", status, r.connected);
		return 1;
	}
}
