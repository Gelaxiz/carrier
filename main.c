#include "carrier.h"

void print_setup(const struct cfg *c) {
	printf("carrier by: gelaxiz\n\n");
	printf("Windows setup for this carrier folder\n\n");
	printf("1. On the Linux computer, run: carrier devices\n");
	printf("   Pick the USB serial adapter with: carrier run --device <name>\n");
	printf("   Or set device in carrier.conf. The program must be running before you dial.\n\n");
	printf("2. On Windows, open Start, Settings, Control Panel, Modems.\n");
	printf("   Add a modem. Do not detect it. Choose Standard %d bps Modem.\n", c->baud);
	printf("   Select the COM port that is the serial cable to this computer.\n\n");
	printf("3. Open the modem properties, Connection.\n");
	printf("   Clear 'Wait for dial tone before dialing'.\n");
	printf("   Open Advanced and set Extra settings to: ATX3\n\n");
	printf("4. Open Dial-Up Networking and make a new connection.\n");
	printf("   Phone number: %s\n", strcmp(c->phone, "any") ? c->phone : "1");
	printf("   Server type: PPP, TCP/IP only.\n");
	printf("   Clear software compression, encrypted password, and log on to network.\n\n");
	printf("5. Open TCP/IP settings for that connection.\n");
	printf("   IP address: server assigned.\n");
	printf("   Primary DNS: %s\n", c->dns1);
	printf("   Secondary DNS: %s\n", c->dns2[0] ? c->dns2 : c->dns1);
	if (c->net_full)
		printf("   Turn ON 'Use default gateway on remote network'. That is full internet.\n\n");
	else
		printf("   Turn OFF 'Use default gateway on remote network'. That is local only.\n\n");
	if (c->auth_pap)
		printf("6. Username: %s\n   Password: the password in carrier.conf\n\n", c->user);
	else
		printf("6. Username and password can be anything. They are not checked.\n\n");
	printf("7. Close HyperTerminal or any other program that has the COM port open, then dial.\n");
	printf("   This computer's address on the link is %s. The Windows address is %s.\n", c->local_ip, c->peer_ip);
	printf("   A page on this computer is http://%s/ if a web server is running there.\n", c->local_ip);
}

void print_help(void) {
	printf("carrier by: gelaxiz\n\n");
	printf("Portable serial PPP host. All of its files stay in one folder.\n\n");
	printf("Usage: carrier [command] [options]\n");
	printf("With no command, a menu opens. Move with the arrow keys.\n\n");
	printf("Commands:\n");
	printf("  ui          Open the arrow-key menu\n");
	printf("  run         Answer calls and start PPP\n");
	printf("  devices     List USB serial devices\n");
	printf("  setup       Show Windows setup steps for the current settings\n");
	printf("  check       Check pppd, the device, and permissions\n");
	printf("  config      Print the settings that would be used\n");
	printf("  status      Show whether this folder's carrier is running\n");
	printf("  stop        Stop this folder's carrier\n");
	printf("  dry-run     Show the PPP command without opening the port\n");
	printf("  self-test   Answer AT and CONNECT on a local pty\n");
	printf("  help        Show this help\n\n");
	printf("Options override carrier.conf:\n");
	printf("  --device auto|/dev/ttyUSB0|0|067b:2303\n");
	printf("  --baud 9600\n");
	printf("  --local-ip 10.99.0.1 --peer-ip 10.99.0.2\n");
	printf("  --dns1 8.8.8.8 --dns2 8.8.8.8\n");
	printf("  --mtu 576 --mru 576 --asyncmap 0\n");
	printf("  --net full|local\n");
	printf("  --auth none|pap --user NAME --password SECRET\n");
	printf("  --vj yes|no --ccp yes|no --bsdcomp yes|no --deflate yes|no\n");
	printf("  --accomp yes|no --pcomp yes|no\n");
	printf("  --echo 0 --idle 0 --max-minutes 0\n");
	printf("  --flow none|crtscts --phone any|1\n");
	printf("  --debug yes|no --persist yes|no --clamp-mss yes|no\n");
	printf("  --sudo auto|no --config FILE --dir FOLDER --force\n");
	printf("  --sounds yes|no --sound-file PATH\n");
}

static int take_opt(struct cfg *c, const char *key, const char *val) {
	if (!val) {
		fprintf(stderr, "carrier: %s needs a value\n", key);
		return -1;
	}
	if (apply_key(c, key, val) != 0) {
		fprintf(stderr, "carrier: bad value for %s\n", key);
		return -1;
	}
	return 0;
}

static int parse_args(struct cfg *c, int argc, char **argv, char *cmd, size_t cmdn) {
	int i;
	cmd[0] = 0;
	for (i = 1; i < argc; i++) {
		char *a = argv[i];
		char *val = NULL;
		char key[64];
		if (a[0] != '-') {
			if (!cmd[0])
				snprintf(cmd, cmdn, "%s", a);
			else {
				fprintf(stderr, "carrier: unexpected %s\n", a);
				return -1;
			}
			continue;
		}
		if (!strcmp(a, "--force")) {
			c->force = 1;
			continue;
		}
		if (!strcmp(a, "--start")) {
			c->start_now = 1;
			continue;
		}
		if (!strncmp(a, "--", 2)) {
			char *eq = strchr(a, '=');
			if (eq) {
				snprintf(key, sizeof key, "%s", a + 2);
				key[eq - (a + 2)] = 0;
				val = eq + 1;
			} else if (i + 1 < argc) {
				snprintf(key, sizeof key, "%s", a + 2);
				val = argv[++i];
			} else {
				fprintf(stderr, "carrier: %s needs a value\n", a);
				return -1;
			}
			if (!strcmp(key, "config")) {
				snprintf(c->config_path, sizeof c->config_path, "%s", val);
				continue;
			}
			if (!strcmp(key, "dir")) {
				snprintf(c->dir, sizeof c->dir, "%s", val);
				continue;
			}
			if (take_opt(c, key, val) != 0)
				return -1;
			continue;
		}
		fprintf(stderr, "carrier: unknown option %s\n", a);
		return -1;
	}
	return 0;
}

void dry_ppp(const struct cfg *c) {
	printf("/usr/sbin/pppd <pty> %d %s local %s passive %s noipv6",
	       c->baud, c->auth_pap ? "require-pap" : "noauth",
	       c->crtscts ? "crtscts" : "nocrtscts", c->ccp ? "nomppe" : "noccp");
	if (!c->vj)
		printf(" novj novjccomp");
	if (!c->bsdcomp)
		printf(" nobsdcomp");
	if (!c->deflate)
		printf(" nodeflate");
	if (!c->accomp)
		printf(" noaccomp");
	if (!c->pcomp)
		printf(" nopcomp");
	printf(" lcp-echo-interval %d", c->echo);
	if (c->idle > 0)
		printf(" idle %d", c->idle);
	printf(" %s:%s ms-dns %s", c->local_ip, c->peer_ip, c->dns1);
	if (c->dns2[0])
		printf(" ms-dns %s", c->dns2);
	printf(" mtu %d mru %d asyncmap %s nodetach", c->mtu, c->mru, c->asyncmap);
	if (c->debug)
		printf(" debug");
	printf(" logfile <dir>/carrier.log\n");
	if (c->net_full)
		printf("net full: masquerade %s out the default route when the link is up\n", c->peer_ip);
	else
		printf("net local: drop forwarded packets from %s, this computer stays reachable\n", c->peer_ip);
}

static int pid_alive(const char *path, int *pid) {
	FILE *f = fopen(path, "r");
	int p = 0;
	if (!f)
		return 0;
	if (fscanf(f, "%d", &p) != 1) {
		fclose(f);
		return 0;
	}
	fclose(f);
	if (p <= 1 || kill(p, 0) != 0)
		return 0;
	if (pid)
		*pid = p;
	return 1;
}

int cmd_status(const struct cfg *c) {
	char path[512], state[64] = "unknown";
	FILE *f;
	int pid = 0;
	note_path(c, "carrier.pid", path, sizeof path);
	printf("carrier by: gelaxiz\n");
	if (!pid_alive(path, &pid)) {
		printf("stopped\n");
		return 0;
	}
	note_path(c, "carrier.state", path, sizeof path);
	f = fopen(path, "r");
	if (f) {
		if (fgets(state, sizeof state, f))
			trim(state);
		fclose(f);
	}
	printf("running pid %d state %s\n", pid, state);
	if (ppp_up()) {
		char peer[32] = "?";
		peer_of_ppp(peer, sizeof peer);
		printf("ppp0 peer %s\n", peer);
	}
	return 0;
}

int cmd_stop(const struct cfg *c) {
	char path[512];
	int pid = 0;
	note_path(c, "carrier.pid", path, sizeof path);
	if (!pid_alive(path, &pid)) {
		printf("carrier is not running\n");
		return 0;
	}
	if (kill(pid, SIGTERM) != 0) {
		perror("carrier");
		return 1;
	}
	printf("stopped pid %d\n", pid);
	return 0;
}

int cmd_check(struct cfg *c) {
	int rc = 0;
	printf("carrier by: gelaxiz\n");
	if (access("/usr/sbin/pppd", X_OK) != 0) {
		printf("pppd: missing\n");
		rc = 1;
	} else
		printf("pppd: ok\n");
	if (access("/usr/sbin/iptables", X_OK) != 0 && access("/sbin/iptables", X_OK) != 0) {
		printf("iptables: missing\n");
		if (c->net_full)
			rc = 1;
	} else
		printf("iptables: ok\n");
	if (resolve_device(c) != 0)
		rc = 1;
	else
		printf("device: %s\n", c->device);
	if (geteuid() != 0)
		printf("root: not root, run will ask for sudo\n");
	else
		printf("root: ok\n");
	if (ppp_up() && !c->force)
		printf("ppp0: already up, run will refuse until it is down\n");
	if (cfg_ok(c) != 0)
		rc = 1;
	else
		printf("config: ok\n");
	return rc;
}

static int ensure_root(struct cfg *c, int argc, char **argv) {
	char *av[64];
	int i, n = 0;
	if (geteuid() == 0 || !c->sudo_auto)
		return 0;
	if (getenv("CARRIER_SUDO")) {
		fprintf(stderr, "carrier: still not root after sudo\n");
		return -1;
	}
	fprintf(stderr, "carrier: root is required for pppd, asking sudo\n");
	setenv("CARRIER_SUDO", "1", 1);
	av[n++] = "sudo";
	av[n++] = "--";
	for (i = 0; i < argc && n < 62; i++)
		av[n++] = argv[i];
	av[n] = NULL;
	execvp("sudo", av);
	perror("sudo");
	return -1;
}

int cmd_run(struct cfg *c, int argc, char **argv) {
	char logpath[512];
	int port;
	if (resolve_device(c) != 0)
		return 1;
	if (cfg_ok(c) != 0)
		return 1;
	if (!c->force && ppp_up()) {
		fprintf(stderr, "carrier: ppp0 is already up. Refusing to start.\n");
		return 1;
	}
	{
		char pidpath[512];
		int pid = 0;
		note_path(c, "carrier.pid", pidpath, sizeof pidpath);
		if (pid_alive(pidpath, &pid)) {
			fprintf(stderr, "carrier: already running as pid %d\n", pid);
			return 1;
		}
	}
	if (ensure_root(c, argc, argv) != 0)
		return 1;
	note_path(c, "carrier.log", logpath, sizeof logpath);
	g_log = fopen(logpath, "a");
	printf("carrier by: gelaxiz\n");
	printf("device %s  baud %d  net %s\n", c->device, c->baud, c->net_full ? "full" : "local");
	printf("%s -> %s  dns %s %s\n", c->local_ip, c->peer_ip, c->dns1, c->dns2);
	port = open_port(c->device, c->baud);
	if (port < 0) {
		fprintf(stderr, "carrier: cannot open %s: %s\n", c->device, strerror(errno));
		return 1;
	}
	{
		char msg[160];
		snprintf(msg, sizeof msg, "port open %s", c->device);
		note(msg);
	}
	return serve(c, port, 0) == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
	struct cfg c;
	char cmd[32];
	char dir[512];
	cfg_defaults(&c);
	if (exe_dir(dir, sizeof dir) == 0)
		snprintf(c.dir, sizeof c.dir, "%s", dir);
	else
		snprintf(c.dir, sizeof c.dir, ".");
	path_join(c.config_path, sizeof c.config_path, c.dir, "carrier.conf");
	if (parse_args(&c, argc, argv, cmd, sizeof cmd) != 0)
		return 2;
	if (c.config_path[0]) {
		int rc = load_config(&c, c.config_path);
		if (rc == -2)
			return 2;
		if (rc == -1 && strcmp(cmd, "help") && strcmp(cmd, "self-test") && strcmp(cmd, "devices"))
			fprintf(stderr, "carrier: no config at %s, using defaults\n", c.config_path);
	}
	/* CLI wins over the file. Parse again onto the loaded config. */
	{
		struct cfg filecfg = c;
		cfg_defaults(&c);
		snprintf(c.dir, sizeof c.dir, "%s", filecfg.dir);
		snprintf(c.config_path, sizeof c.config_path, "%s", filecfg.config_path);
		c = filecfg;
		if (parse_args(&c, argc, argv, cmd, sizeof cmd) != 0)
			return 2;
	}
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGPIPE, SIG_IGN);
	if (!cmd[0]) {
		if (!isatty(0) || !isatty(1)) {
			print_help();
			return 0;
		}
		return ui_main(&c, argv[0]);
	}
	if (!strcmp(cmd, "ui"))
		return ui_main(&c, argv[0]);
	if (!strcmp(cmd, "help") || !strcmp(cmd, "--help") || !strcmp(cmd, "-h")) {
		print_help();
		return 0;
	}
	if (!strcmp(cmd, "devices"))
		return list_devices();
	if (!strcmp(cmd, "setup")) {
		print_setup(&c);
		return 0;
	}
	if (!strcmp(cmd, "config")) {
		print_config(&c);
		return 0;
	}
	if (!strcmp(cmd, "dry-run")) {
		if (cfg_ok(&c) != 0)
			return 1;
		printf("carrier by: gelaxiz\n");
		dry_ppp(&c);
		return 0;
	}
	if (!strcmp(cmd, "self-test"))
		return self_test(&c);
	if (!strcmp(cmd, "status"))
		return cmd_status(&c);
	if (!strcmp(cmd, "stop"))
		return cmd_stop(&c);
	if (!strcmp(cmd, "check"))
		return cmd_check(&c);
	if (!strcmp(cmd, "run"))
		return cmd_run(&c, argc, argv);
	fprintf(stderr, "carrier: unknown command %s\n", cmd);
	print_help();
	return 2;
}
