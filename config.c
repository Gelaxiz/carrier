#include "carrier.h"

void cfg_defaults(struct cfg *c) {
	memset(c, 0, sizeof *c);
	snprintf(c->device, sizeof c->device, "auto");
	c->baud = 9600;
	snprintf(c->local_ip, sizeof c->local_ip, "10.99.0.1");
	snprintf(c->peer_ip, sizeof c->peer_ip, "10.99.0.2");
	snprintf(c->dns1, sizeof c->dns1, "8.8.8.8");
	snprintf(c->dns2, sizeof c->dns2, "8.8.8.8");
	c->mtu = 576;
	c->mru = 576;
	c->net_full = 1;
	c->auth_pap = 0;
	snprintf(c->user, sizeof c->user, "guest");
	snprintf(c->password, sizeof c->password, "guest");
	snprintf(c->asyncmap, sizeof c->asyncmap, "0");
	c->vj = 1;
	c->accomp = 1;
	c->pcomp = 1;
	snprintf(c->phone, sizeof c->phone, "any");
	c->persist = 1;
	c->clamp_mss = 1;
	c->sudo_auto = 1;
	c->sounds = 0;
}

static int yesno(const char *v, int *out) {
	if (!strcmp(v, "yes") || !strcmp(v, "on") || !strcmp(v, "1") || !strcmp(v, "true")) {
		*out = 1;
		return 0;
	}
	if (!strcmp(v, "no") || !strcmp(v, "off") || !strcmp(v, "0") || !strcmp(v, "false")) {
		*out = 0;
		return 0;
	}
	return -1;
}

static int valid_ip(const char *s) {
	struct in_addr a;
	return inet_pton(AF_INET, s, &a) == 1;
}

int apply_key(struct cfg *c, const char *key, const char *val) {
	int b;
	if (!strcmp(key, "device"))
		snprintf(c->device, sizeof c->device, "%s", val);
	else if (!strcmp(key, "baud"))
		c->baud = atoi(val);
	else if (!strcmp(key, "local-ip"))
		snprintf(c->local_ip, sizeof c->local_ip, "%s", val);
	else if (!strcmp(key, "peer-ip"))
		snprintf(c->peer_ip, sizeof c->peer_ip, "%s", val);
	else if (!strcmp(key, "dns1"))
		snprintf(c->dns1, sizeof c->dns1, "%s", val);
	else if (!strcmp(key, "dns2"))
		snprintf(c->dns2, sizeof c->dns2, "%s", val);
	else if (!strcmp(key, "mtu"))
		c->mtu = atoi(val);
	else if (!strcmp(key, "mru"))
		c->mru = atoi(val);
	else if (!strcmp(key, "net")) {
		if (!strcmp(val, "full"))
			c->net_full = 1;
		else if (!strcmp(val, "local"))
			c->net_full = 0;
		else
			return -1;
	} else if (!strcmp(key, "auth")) {
		if (!strcmp(val, "none"))
			c->auth_pap = 0;
		else if (!strcmp(val, "pap"))
			c->auth_pap = 1;
		else
			return -1;
	} else if (!strcmp(key, "user"))
		snprintf(c->user, sizeof c->user, "%s", val);
	else if (!strcmp(key, "password"))
		snprintf(c->password, sizeof c->password, "%s", val);
	else if (!strcmp(key, "asyncmap"))
		snprintf(c->asyncmap, sizeof c->asyncmap, "%s", val);
	else if (!strcmp(key, "vj"))
		return yesno(val, &c->vj);
	else if (!strcmp(key, "ccp"))
		return yesno(val, &c->ccp);
	else if (!strcmp(key, "bsdcomp"))
		return yesno(val, &c->bsdcomp);
	else if (!strcmp(key, "deflate"))
		return yesno(val, &c->deflate);
	else if (!strcmp(key, "accomp"))
		return yesno(val, &c->accomp);
	else if (!strcmp(key, "pcomp"))
		return yesno(val, &c->pcomp);
	else if (!strcmp(key, "echo"))
		c->echo = atoi(val);
	else if (!strcmp(key, "idle"))
		c->idle = atoi(val);
	else if (!strcmp(key, "flow")) {
		if (!strcmp(val, "none"))
			c->crtscts = 0;
		else if (!strcmp(val, "crtscts"))
			c->crtscts = 1;
		else
			return -1;
	} else if (!strcmp(key, "phone"))
		snprintf(c->phone, sizeof c->phone, "%s", val);
	else if (!strcmp(key, "debug"))
		return yesno(val, &c->debug);
	else if (!strcmp(key, "persist"))
		return yesno(val, &c->persist);
	else if (!strcmp(key, "clamp-mss"))
		return yesno(val, &c->clamp_mss);
	else if (!strcmp(key, "max-minutes"))
		c->max_minutes = atoi(val);
	else if (!strcmp(key, "sudo")) {
		if (!strcmp(val, "auto"))
			c->sudo_auto = 1;
		else if (!yesno(val, &b))
			c->sudo_auto = b;
		else
			return -1;
	} else if (!strcmp(key, "sounds"))
		return yesno(val, &c->sounds);
	else if (!strcmp(key, "sound-file")) {
		if (!strcmp(val, "auto")) {
			c->sound_file[0] = 0;
			return 0;
		}
		if (val[0] == '-' || strlen(val) >= sizeof c->sound_file)
			return -1;
		snprintf(c->sound_file, sizeof c->sound_file, "%s", val);
	} else
		return -1;
	return 0;
}

int load_config(struct cfg *c, const char *path) {
	FILE *f;
	char line[512];
	int n = 0;
	f = fopen(path, "r");
	if (!f)
		return -1;
	while (fgets(line, sizeof line, f)) {
		char *hash, *sp, key[64], val[256];
		n++;
		trim(line);
		if (!line[0] || line[0] == '#')
			continue;
		hash = strchr(line, '#');
		if (hash && (hash == line || isspace((unsigned char)hash[-1])))
			*hash = 0;
		trim(line);
		sp = strpbrk(line, " \t=");
		if (!sp) {
			fprintf(stderr, "carrier: %s:%d: missing value\n", path, n);
			fclose(f);
			return -2;
		}
		*sp = 0;
		if (strlen(line) >= sizeof key) {
			fprintf(stderr, "carrier: %s:%d: setting name is too long\n", path, n);
			fclose(f);
			return -2;
		}
		snprintf(key, sizeof key, "%s", line);
		sp++;
		while (*sp == ' ' || *sp == '\t' || *sp == '=')
			sp++;
		snprintf(val, sizeof val, "%s", sp);
		trim(key);
		trim(val);
		if (apply_key(c, key, val) != 0) {
			fprintf(stderr, "carrier: %s:%d: bad setting %s\n", path, n, key);
			fclose(f);
			return -2;
		}
	}
	fclose(f);
	return 0;
}

int cfg_ok(const struct cfg *c) {
	int speeds[] = {300, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};
	int i, ok = 0;
	if (!valid_ip(c->local_ip) || !valid_ip(c->peer_ip)) {
		fprintf(stderr, "carrier: local-ip and peer-ip must be IPv4 addresses\n");
		return -1;
	}
	if (!valid_ip(c->dns1) || (c->dns2[0] && !valid_ip(c->dns2))) {
		fprintf(stderr, "carrier: dns1 and dns2 must be IPv4 addresses\n");
		return -1;
	}
	for (i = 0; i < (int)(sizeof speeds / sizeof speeds[0]); i++)
		if (speeds[i] == c->baud)
			ok = 1;
	if (!ok) {
		fprintf(stderr, "carrier: baud must be 300, 1200, 2400, 4800, 9600, 19200, 38400, 57600 or 115200\n");
		return -1;
	}
	if (c->mtu < 128 || c->mtu > 1500 || c->mru < 128 || c->mru > 1500) {
		fprintf(stderr, "carrier: mtu and mru must be between 128 and 1500\n");
		return -1;
	}
	if (c->auth_pap && (!c->user[0] || !c->password[0])) {
		fprintf(stderr, "carrier: pap auth needs a user and a password\n");
		return -1;
	}
	return 0;
}

int save_config(const struct cfg *c) {
	FILE *f;
	const char *path = c->config_path[0] ? c->config_path : "carrier.conf";
	f = fopen(path, "w");
	if (!f)
		return -1;
	fprintf(f, "# carrier settings. One key per line.\n");
	fprintf(f, "device %s\n", c->device);
	fprintf(f, "baud %d\n", c->baud);
	fprintf(f, "local-ip %s\n", c->local_ip);
	fprintf(f, "peer-ip %s\n", c->peer_ip);
	fprintf(f, "dns1 %s\n", c->dns1);
	fprintf(f, "dns2 %s\n", c->dns2);
	fprintf(f, "mtu %d\n", c->mtu);
	fprintf(f, "mru %d\n", c->mru);
	fprintf(f, "net %s\n", c->net_full ? "full" : "local");
	fprintf(f, "auth %s\n", c->auth_pap ? "pap" : "none");
	fprintf(f, "user %s\n", c->user);
	fprintf(f, "password %s\n", c->password);
	fprintf(f, "asyncmap %s\n", c->asyncmap);
	fprintf(f, "vj %s\n", c->vj ? "yes" : "no");
	fprintf(f, "ccp %s\n", c->ccp ? "yes" : "no");
	fprintf(f, "bsdcomp %s\n", c->bsdcomp ? "yes" : "no");
	fprintf(f, "deflate %s\n", c->deflate ? "yes" : "no");
	fprintf(f, "accomp %s\n", c->accomp ? "yes" : "no");
	fprintf(f, "pcomp %s\n", c->pcomp ? "yes" : "no");
	fprintf(f, "echo %d\n", c->echo);
	fprintf(f, "idle %d\n", c->idle);
	fprintf(f, "flow %s\n", c->crtscts ? "crtscts" : "none");
	fprintf(f, "phone %s\n", c->phone);
	fprintf(f, "debug %s\n", c->debug ? "yes" : "no");
	fprintf(f, "persist %s\n", c->persist ? "yes" : "no");
	fprintf(f, "clamp-mss %s\n", c->clamp_mss ? "yes" : "no");
	fprintf(f, "max-minutes %d\n", c->max_minutes);
	fprintf(f, "sudo %s\n", c->sudo_auto ? "auto" : "no");
	fprintf(f, "sounds %s\n", c->sounds ? "yes" : "no");
	if (c->sound_file[0])
		fprintf(f, "sound-file %s\n", c->sound_file);
	if (fclose(f) != 0)
		return -1;
	return 0;
}

void print_config(const struct cfg *c) {
	printf("device %s\n", c->device);
	printf("baud %d\n", c->baud);
	printf("local-ip %s\n", c->local_ip);
	printf("peer-ip %s\n", c->peer_ip);
	printf("dns1 %s\n", c->dns1);
	printf("dns2 %s\n", c->dns2);
	printf("mtu %d\n", c->mtu);
	printf("mru %d\n", c->mru);
	printf("net %s\n", c->net_full ? "full" : "local");
	printf("auth %s\n", c->auth_pap ? "pap" : "none");
	printf("user %s\n", c->user);
	printf("password %s\n", c->auth_pap ? "(set)" : "(unused)");
	printf("asyncmap %s\n", c->asyncmap);
	printf("vj %s\n", c->vj ? "yes" : "no");
	printf("ccp %s\n", c->ccp ? "yes" : "no");
	printf("bsdcomp %s\n", c->bsdcomp ? "yes" : "no");
	printf("deflate %s\n", c->deflate ? "yes" : "no");
	printf("accomp %s\n", c->accomp ? "yes" : "no");
	printf("pcomp %s\n", c->pcomp ? "yes" : "no");
	printf("echo %d\n", c->echo);
	printf("idle %d\n", c->idle);
	printf("flow %s\n", c->crtscts ? "crtscts" : "none");
	printf("phone %s\n", c->phone);
	printf("debug %s\n", c->debug ? "yes" : "no");
	printf("persist %s\n", c->persist ? "yes" : "no");
	printf("clamp-mss %s\n", c->clamp_mss ? "yes" : "no");
	printf("max-minutes %d\n", c->max_minutes);
	printf("sudo %s\n", c->sudo_auto ? "auto" : "no");
	printf("sounds %s\n", c->sounds ? "yes" : "no");
	printf("sound-file %s\n", c->sound_file[0] ? c->sound_file : "auto");
	printf("dir %s\n", c->dir);
}
