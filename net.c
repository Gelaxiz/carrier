#include "carrier.h"

int ppp_up(void) {
	struct ifreq ifr;
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0)
		return 0;
	memset(&ifr, 0, sizeof ifr);
	snprintf(ifr.ifr_name, IFNAMSIZ, "ppp0");
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) < 0) {
		close(fd);
		return 0;
	}
	close(fd);
	return 1;
}

static int default_iface(char *out, size_t n) {
	FILE *f = fopen("/proc/net/route", "r");
	char line[256];
	if (!f)
		return -1;
	if (!fgets(line, sizeof line, f)) {
		fclose(f);
		return -1;
	}
	while (fgets(line, sizeof line, f)) {
		char ifn[32];
		unsigned dest = 1, gw = 0;
		if (sscanf(line, "%31s %x %x", ifn, &dest, &gw) == 3 && dest == 0) {
			snprintf(out, n, "%s", ifn);
			fclose(f);
			return 0;
		}
	}
	fclose(f);
	return -1;
}

int peer_of_ppp(char *out, size_t n) {
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct ifreq ifr;
	struct sockaddr_in *a;
	char buf[32];
	if (fd < 0)
		return -1;
	memset(&ifr, 0, sizeof ifr);
	snprintf(ifr.ifr_name, IFNAMSIZ, "ppp0");
	if (ioctl(fd, SIOCGIFDSTADDR, &ifr) < 0) {
		close(fd);
		return -1;
	}
	close(fd);
	a = (struct sockaddr_in *)&ifr.ifr_dstaddr;
	if (!inet_ntop(AF_INET, &a->sin_addr, buf, sizeof buf))
		return -1;
	if (!strcmp(buf, "0.0.0.0"))
		return -1;
	snprintf(out, n, "%s", buf);
	return 0;
}

static int run_argv(char *const av[]) {
	pid_t p = fork();
	int st = 0;
	if (p < 0)
		return -1;
	if (p == 0) {
		execvp(av[0], av);
		_exit(127);
	}
	if (waitpid(p, &st, 0) < 0)
		return -1;
	if (!WIFEXITED(st))
		return -1;
	return WEXITSTATUS(st);
}

void rules_clear(const struct cfg *c) {
	char path[512], line[512];
	FILE *f;
	note_path(c, "carrier.rules", path, sizeof path);
	f = fopen(path, "r");
	if (!f)
		return;
	while (fgets(line, sizeof line, f)) {
		char *av[24];
		int n = 0;
		char *tok = strtok(line, " \t\r\n");
		av[n++] = "iptables";
		while (tok && n < 23) {
			av[n++] = tok;
			tok = strtok(NULL, " \t\r\n");
		}
		av[n] = NULL;
		if (n > 1)
			run_argv(av);
	}
	fclose(f);
	remove(path);
}

static int rules_add(const struct cfg *c, char *const addv[], char *const delv[]) {
	char path[512];
	FILE *f;
	int i;
	if (run_argv(addv) != 0)
		return -1;
	note_path(c, "carrier.rules", path, sizeof path);
	f = fopen(path, "a");
	if (!f)
		return -1;
	for (i = 1; delv[i]; i++) {
		if (i > 1)
			fputc(' ', f);
		fputs(delv[i], f);
	}
	fputc('\n', f);
	fclose(f);
	return 0;
}

void nat_apply(const struct cfg *c, const char *peer) {
	char iface[32], src[64];
	snprintf(src, sizeof src, "%s/32", peer);
	rules_clear(c);
	if (!c->net_full) {
		char *add[] = {"iptables", "-I", "FORWARD", "1", "-s", src, "-m", "comment", "--comment", "carrier", "-j", "DROP", NULL};
		char *del[] = {"iptables", "-D", "FORWARD", "-s", src, "-m", "comment", "--comment", "carrier", "-j", "DROP", NULL};
		if (rules_add(c, add, del) != 0)
			note("local filter was not installed");
		else
			note("local only: forwarded traffic from the caller is dropped");
		return;
	}
	if (default_iface(iface, sizeof iface) != 0) {
		note("no default route, internet sharing skipped");
		return;
	}
	{
		char *add[] = {"iptables", "-t", "nat", "-A", "POSTROUTING", "-s", src, "-o", iface, "-m", "comment", "--comment", "carrier", "-j", "MASQUERADE", NULL};
		char *del[] = {"iptables", "-t", "nat", "-D", "POSTROUTING", "-s", src, "-o", iface, "-m", "comment", "--comment", "carrier", "-j", "MASQUERADE", NULL};
		char *fadd[] = {"iptables", "-I", "FORWARD", "1", "-s", src, "-m", "comment", "--comment", "carrier", "-j", "ACCEPT", NULL};
		char *fdel[] = {"iptables", "-D", "FORWARD", "-s", src, "-m", "comment", "--comment", "carrier", "-j", "ACCEPT", NULL};
		char *radd[] = {"iptables", "-I", "FORWARD", "1", "-d", src, "-m", "conntrack", "--ctstate", "RELATED,ESTABLISHED", "-m", "comment", "--comment", "carrier", "-j", "ACCEPT", NULL};
		char *rdel[] = {"iptables", "-D", "FORWARD", "-d", src, "-m", "conntrack", "--ctstate", "RELATED,ESTABLISHED", "-m", "comment", "--comment", "carrier", "-j", "ACCEPT", NULL};
		if (rules_add(c, add, del) != 0 || rules_add(c, fadd, fdel) != 0 || rules_add(c, radd, rdel) != 0) {
			note("internet sharing rules failed");
			return;
		}
		if (c->clamp_mss) {
			char *madd[] = {"iptables", "-t", "mangle", "-A", "FORWARD", "-p", "tcp", "--tcp-flags", "SYN,RST", "SYN", "-s", src, "-m", "comment", "--comment", "carrier", "-j", "TCPMSS", "--clamp-mss-to-pmtu", NULL};
			char *mdel[] = {"iptables", "-t", "mangle", "-D", "FORWARD", "-p", "tcp", "--tcp-flags", "SYN,RST", "SYN", "-s", src, "-m", "comment", "--comment", "carrier", "-j", "TCPMSS", "--clamp-mss-to-pmtu", NULL};
			rules_add(c, madd, mdel);
		}
		{
			char msg[128];
			snprintf(msg, sizeof msg, "internet sharing on via %s for %s", iface, peer);
			note(msg);
		}
	}
}

void write_state(const struct cfg *c, const char *state) {
	char path[512];
	FILE *f;
	note_path(c, "carrier.state", path, sizeof path);
	f = fopen(path, "w");
	if (!f)
		return;
	fputs(state, f);
	fputc('\n', f);
	fclose(f);
}
