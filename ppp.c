#include "carrier.h"

static int write_secrets(const struct cfg *c) {
	char path[512];
	FILE *f;
	note_path(c, "carrier.pap-secrets", path, sizeof path);
	f = fopen(path, "w");
	if (!f)
		return -1;
	fprintf(f, "# client server secret addresses\n%s * %s *\n", c->user, c->password);
	fclose(f);
	chmod(path, 0600);
	return 0;
}

pid_t start_ppp(const struct cfg *c, const char *slave, int portfd, int master) {
	char logfile[512], secrets[512], baud[16], mtu[16], mru[16], echo[16], idle[16], addrs[80];
	pid_t pid;
	note_path(c, "carrier.log", logfile, sizeof logfile);
	note_path(c, "carrier.pap-secrets", secrets, sizeof secrets);
	snprintf(baud, sizeof baud, "%d", c->baud);
	snprintf(mtu, sizeof mtu, "%d", c->mtu);
	snprintf(mru, sizeof mru, "%d", c->mru);
	snprintf(echo, sizeof echo, "%d", c->echo);
	snprintf(idle, sizeof idle, "%d", c->idle);
	snprintf(addrs, sizeof addrs, "%s:%s", c->local_ip, c->peer_ip);
	if (c->auth_pap && write_secrets(c) != 0)
		return -1;
	pid = fork();
	if (pid < 0)
		return -1;
	if (pid == 0) {
		char *av[64];
		int n = 0, err;
		if (portfd >= 0)
			close(portfd);
		if (master >= 0)
			close(master);
		err = open(logfile, O_WRONLY | O_CREAT | O_APPEND, 0644);
		if (err >= 0) {
			dup2(err, 2);
			if (err != 2)
				close(err);
		}
		av[n++] = "/usr/sbin/pppd";
		av[n++] = (char *)slave;
		av[n++] = baud;
		av[n++] = c->auth_pap ? "require-pap" : "noauth";
		if (c->auth_pap) {
			av[n++] = "pap-secrets";
			av[n++] = secrets;
			av[n++] = "name";
			av[n++] = "carrier";
		}
		av[n++] = "local";
		av[n++] = c->crtscts ? "crtscts" : "nocrtscts";
		av[n++] = "passive";
		if (!c->ccp)
			av[n++] = "noccp";
		av[n++] = "noipv6";
		if (c->ccp)
			av[n++] = "nomppe";
		if (!c->vj) {
			av[n++] = "novj";
			av[n++] = "novjccomp";
		}
		if (!c->bsdcomp)
			av[n++] = "nobsdcomp";
		if (!c->deflate)
			av[n++] = "nodeflate";
		if (!c->accomp)
			av[n++] = "noaccomp";
		if (!c->pcomp)
			av[n++] = "nopcomp";
		av[n++] = "lcp-echo-interval";
		av[n++] = echo;
		if (c->idle > 0) {
			av[n++] = "idle";
			av[n++] = idle;
		}
		av[n++] = addrs;
		av[n++] = "ms-dns";
		av[n++] = (char *)c->dns1;
		if (c->dns2[0]) {
			av[n++] = "ms-dns";
			av[n++] = (char *)c->dns2;
		}
		av[n++] = "mtu";
		av[n++] = mtu;
		av[n++] = "mru";
		av[n++] = mru;
		av[n++] = "asyncmap";
		av[n++] = (char *)c->asyncmap;
		av[n++] = "nodetach";
		if (c->debug)
			av[n++] = "debug";
		av[n++] = "logfile";
		av[n++] = logfile;
		av[n++] = NULL;
		execv(av[0], av);
		_exit(127);
	}
	return pid;
}
