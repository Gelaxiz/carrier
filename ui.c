#include "carrier.h"

enum {
	KEY_NONE = 0,
	KEY_UP = 1000,
	KEY_DOWN,
	KEY_LEFT,
	KEY_RIGHT,
	KEY_ENTER,
	KEY_ESC,
	KEY_BACK
};

enum {
	SET_DEVICE, SET_BAUD, SET_LOCAL, SET_PEER, SET_DNS1, SET_DNS2,
	SET_MTU, SET_MRU, SET_NET, SET_AUTH, SET_USER, SET_PASS,
	SET_MAP, SET_VJ, SET_CCP, SET_BSD, SET_DEFLATE, SET_ACCOMP, SET_PCOMP,
	SET_ECHO, SET_IDLE, SET_FLOW, SET_PHONE, SET_DEBUG, SET_PERSIST,
	SET_CLAMP, SET_MINUTES, SET_SUDO, SET_FORCE, SET_N
};

enum { ACT_RUN, ACT_DEVICES, ACT_SETUP, ACT_CHECK, ACT_STATUS, ACT_STOP, ACT_N };

static struct termios ui_old;
static int ui_raw;
static volatile sig_atomic_t ui_winch;
static unsigned char kb[64];
static int kb_len, kb_pos;

static void on_winch(int sig) {
	(void)sig;
	ui_winch = 1;
}

static void ui_restore(void) {
	if (!ui_raw)
		return;
	tcsetattr(0, TCSANOW, &ui_old);
	write(1, "\033[?25h\033[?1049l", 14);
	ui_raw = 0;
}

static int ui_enter(void) {
	struct termios raw;
	if (!isatty(0) || !isatty(1))
		return -1;
	if (tcgetattr(0, &ui_old) != 0)
		return -1;
	raw = ui_old;
	raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
	raw.c_cc[VMIN] = 0;
	raw.c_cc[VTIME] = 0;
	if (tcsetattr(0, TCSANOW, &raw) != 0)
		return -1;
	write(1, "\033[?1049h\033[?25l", 14);
	ui_raw = 1;
	kb_len = kb_pos = 0;
	return 0;
}

static int take(int wait_ms) {
	struct pollfd p = {.fd = 0, .events = POLLIN};
	if (kb_pos < kb_len)
		return kb[kb_pos++];
	if (poll(&p, 1, wait_ms) <= 0)
		return -1;
	kb_pos = 0;
	kb_len = (int)read(0, kb, sizeof kb);
	if (kb_len <= 0) {
		kb_len = 0;
		return -1;
	}
	return kb[kb_pos++];
}

static int read_key(void) {
	int b = take(200);
	int n1, n2;
	if (b < 0)
		return KEY_NONE;
	if (b == '\r' || b == '\n')
		return KEY_ENTER;
	if (b == 127 || b == 8)
		return KEY_BACK;
	if (b != 27)
		return b;
	n1 = take(80);
	if (n1 < 0)
		return KEY_ESC;
	if (n1 != '[' && n1 != 'O')
		return KEY_NONE;
	n2 = take(80);
	while ((n2 >= '0' && n2 <= '9') || n2 == ';')
		n2 = take(80);
	if (n2 == 'A')
		return KEY_UP;
	if (n2 == 'B')
		return KEY_DOWN;
	if (n2 == 'C')
		return KEY_RIGHT;
	if (n2 == 'D')
		return KEY_LEFT;
	return KEY_NONE;
}

static void term_size(int *rows, int *cols) {
	struct winsize ws;
	*rows = 24;
	*cols = 80;
	if (ioctl(1, TIOCGWINSZ, &ws) == 0) {
		if (ws.ws_row > 4)
			*rows = ws.ws_row;
		if (ws.ws_col > 20)
			*cols = ws.ws_col;
	}
}

static void draw_line(int y, int sel, int cols, const char *text) {
	int n = (int)strlen(text);
	if (n > cols - 1)
		n = cols - 1;
	printf("\033[%d;1H", y);
	if (sel)
		printf("\033[7m");
	fwrite(text, 1, (size_t)n, stdout);
	if (sel)
		printf("\033[0m");
	printf("\033[K");
}

static void pause_screen(void) {
	printf("\npress enter to return\n");
	fflush(stdout);
	for (;;) {
		int key = read_key();
		if (key == KEY_ENTER || key == 'q' || key == KEY_ESC || g_stop)
			break;
	}
}

static const char *act_name(int i) {
	static const char *names[] = {
		"Run", "Devices", "Windows setup", "Check", "Status", "Stop"
	};
	return names[i];
}

static const char *set_label(int i) {
	static const char *names[] = {
		"device", "baud", "local-ip", "peer-ip", "dns1", "dns2",
		"mtu", "mru", "net", "auth", "user", "password",
		"asyncmap", "vj", "ccp", "bsdcomp", "deflate", "accomp", "pcomp",
		"echo", "idle", "flow", "phone", "debug", "persist",
		"clamp-mss", "max-minutes", "sudo", "force"
	};
	return names[i];
}

static int set_text(int i) {
	return i == SET_DEVICE || i == SET_LOCAL || i == SET_PEER || i == SET_DNS1 ||
	       i == SET_DNS2 || i == SET_USER || i == SET_PASS || i == SET_MAP || i == SET_PHONE;
}

static void set_value(const struct cfg *c, int i, char *out, size_t n) {
	switch (i) {
	case SET_DEVICE: snprintf(out, n, "%s", c->device); break;
	case SET_BAUD: snprintf(out, n, "%d", c->baud); break;
	case SET_LOCAL: snprintf(out, n, "%s", c->local_ip); break;
	case SET_PEER: snprintf(out, n, "%s", c->peer_ip); break;
	case SET_DNS1: snprintf(out, n, "%s", c->dns1); break;
	case SET_DNS2: snprintf(out, n, "%s", c->dns2); break;
	case SET_MTU: snprintf(out, n, "%d", c->mtu); break;
	case SET_MRU: snprintf(out, n, "%d", c->mru); break;
	case SET_NET: snprintf(out, n, "%s", c->net_full ? "full" : "local"); break;
	case SET_AUTH: snprintf(out, n, "%s", c->auth_pap ? "pap" : "none"); break;
	case SET_USER: snprintf(out, n, "%s", c->user); break;
	case SET_PASS: snprintf(out, n, "%s", c->password); break;
	case SET_MAP: snprintf(out, n, "%s", c->asyncmap); break;
	case SET_VJ: snprintf(out, n, "%s", c->vj ? "yes" : "no"); break;
	case SET_CCP: snprintf(out, n, "%s", c->ccp ? "yes" : "no"); break;
	case SET_BSD: snprintf(out, n, "%s", c->bsdcomp ? "yes" : "no"); break;
	case SET_DEFLATE: snprintf(out, n, "%s", c->deflate ? "yes" : "no"); break;
	case SET_ACCOMP: snprintf(out, n, "%s", c->accomp ? "yes" : "no"); break;
	case SET_PCOMP: snprintf(out, n, "%s", c->pcomp ? "yes" : "no"); break;
	case SET_ECHO: snprintf(out, n, "%d", c->echo); break;
	case SET_IDLE: snprintf(out, n, "%d", c->idle); break;
	case SET_FLOW: snprintf(out, n, "%s", c->crtscts ? "crtscts" : "none"); break;
	case SET_PHONE: snprintf(out, n, "%s", c->phone); break;
	case SET_DEBUG: snprintf(out, n, "%s", c->debug ? "yes" : "no"); break;
	case SET_PERSIST: snprintf(out, n, "%s", c->persist ? "yes" : "no"); break;
	case SET_CLAMP: snprintf(out, n, "%s", c->clamp_mss ? "yes" : "no"); break;
	case SET_MINUTES: snprintf(out, n, "%d", c->max_minutes); break;
	case SET_SUDO: snprintf(out, n, "%s", c->sudo_auto ? "auto" : "no"); break;
	default: snprintf(out, n, "%s", c->force ? "yes" : "no"); break;
	}
}

static void hint_for(int cursor, char *out, size_t n) {
	if (cursor < ACT_N) {
		snprintf(out, n, "enter runs %s", act_name(cursor));
		return;
	}
	if (set_text(cursor - ACT_N))
		snprintf(out, n, "left and right change it, enter types a new value");
	else
		snprintf(out, n, "left and right change %s", set_label(cursor - ACT_N));
}

static void nudge(int *v, int dir, int step, int lo, int hi) {
	int next = *v + (dir > 0 ? step : -step);
	if (next < lo)
		next = lo;
	if (next > hi)
		next = hi;
	*v = next;
}

static void cycle_baud(struct cfg *c, int dir) {
	static const int speeds[] = {300, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};
	int i, at = 4;
	for (i = 0; i < 9; i++)
		if (speeds[i] == c->baud)
			at = i;
	at = (at + (dir > 0 ? 1 : 8)) % 9;
	c->baud = speeds[at];
}

static void cycle_device(struct cfg *c, int dir) {
	char names[16][32];
	char items[17][32];
	int n = device_names(names, 16);
	int i, at = 0, count = 1;
	memcpy(items[0], "auto", 5);
	for (i = 0; i < n && count < 17; i++) {
		memcpy(items[count], names[i], 32);
		count++;
	}
	for (i = 0; i < count; i++) {
		if (!strcmp(c->device, items[i]) || (strncmp(c->device, "/dev/", 5) == 0 && !strcmp(c->device + 5, items[i])))
			at = i;
	}
	at = (at + (dir > 0 ? 1 : count - 1)) % count;
	snprintf(c->device, sizeof c->device, "%s", items[at]);
}

static void adjust(struct cfg *c, int i, int dir) {
	if (i == SET_DEVICE)
		cycle_device(c, dir);
	else if (i == SET_BAUD)
		cycle_baud(c, dir);
	else if (i == SET_MTU)
		nudge(&c->mtu, dir, 8, 128, 1500);
	else if (i == SET_MRU)
		nudge(&c->mru, dir, 8, 128, 1500);
	else if (i == SET_NET)
		c->net_full = !c->net_full;
	else if (i == SET_AUTH)
		c->auth_pap = !c->auth_pap;
	else if (i == SET_VJ)
		c->vj = !c->vj;
	else if (i == SET_CCP)
		c->ccp = !c->ccp;
	else if (i == SET_BSD)
		c->bsdcomp = !c->bsdcomp;
	else if (i == SET_DEFLATE)
		c->deflate = !c->deflate;
	else if (i == SET_ACCOMP)
		c->accomp = !c->accomp;
	else if (i == SET_PCOMP)
		c->pcomp = !c->pcomp;
	else if (i == SET_ECHO)
		nudge(&c->echo, dir, 1, 0, 60);
	else if (i == SET_IDLE)
		nudge(&c->idle, dir, 30, 0, 86400);
	else if (i == SET_FLOW)
		c->crtscts = !c->crtscts;
	else if (i == SET_PHONE) {
		if (!strcmp(c->phone, "any"))
			snprintf(c->phone, sizeof c->phone, "1");
		else
			snprintf(c->phone, sizeof c->phone, "any");
	} else if (i == SET_DEBUG)
		c->debug = !c->debug;
	else if (i == SET_PERSIST)
		c->persist = !c->persist;
	else if (i == SET_CLAMP)
		c->clamp_mss = !c->clamp_mss;
	else if (i == SET_MINUTES)
		nudge(&c->max_minutes, dir, 1, 0, 1440);
	else if (i == SET_SUDO)
		c->sudo_auto = !c->sudo_auto;
	else if (i == SET_FORCE)
		c->force = !c->force;
}

static int edit_text(struct cfg *c, int which) {
	char buf[128], before[128];
	int len, key;
	const char *keyname = set_label(which);
	set_value(c, which, before, sizeof before);
	snprintf(buf, sizeof buf, "%s", before);
	len = (int)strlen(buf);
	for (;;) {
		int rows, cols;
		char line[256];
		term_size(&rows, &cols);
		printf("\033[H\033[J");
		draw_line(1, 0, cols, " carrier by: gelaxiz");
		draw_line(2, 0, cols, " type the value, enter keeps it, esc cancels");
		snprintf(line, sizeof line, " %s", keyname);
		draw_line(4, 0, cols, line);
		snprintf(line, sizeof line, " > %s_", buf);
		draw_line(5, 1, cols, line);
		fflush(stdout);
		key = read_key();
		if (g_stop)
			return -1;
		if (key == KEY_NONE)
			continue;
		if (key == KEY_ESC)
			return 0;
		if (key == KEY_ENTER) {
			if (apply_key(c, keyname, buf) != 0 || cfg_ok(c) != 0) {
				apply_key(c, keyname, before);
				return 0;
			}
			return 1;
		}
		if (key == KEY_BACK && len > 0)
			buf[--len] = 0;
		else if (key >= 32 && key < 127 && len < (int)sizeof buf - 1) {
			buf[len++] = (char)key;
			buf[len] = 0;
		}
	}
}

static void run_action(struct cfg *c, const char *argv0) {
	struct cfg tmp = *c;
	char *av[8];
	int n = 0;
	ui_restore();
	printf("\033[?25h");
	fflush(stdout);
	save_config(c);
	av[n++] = (char *)argv0;
	av[n++] = "run";
	av[n++] = "--config";
	av[n++] = c->config_path;
	av[n++] = "--dir";
	av[n++] = c->dir;
	if (c->force)
		av[n++] = "--force";
	av[n] = NULL;
	cmd_run(&tmp, n, av);
	pause_screen();
	ui_enter();
}

static void do_action(struct cfg *c, int act, const char *argv0) {
	struct cfg tmp = *c;
	if (act == ACT_RUN) {
		run_action(c, argv0);
		return;
	}
	ui_restore();
	printf("\033[?25h");
	if (act == ACT_DEVICES)
		list_devices();
	else if (act == ACT_SETUP)
		print_setup(&tmp);
	else if (act == ACT_CHECK)
		cmd_check(&tmp);
	else if (act == ACT_STATUS)
		cmd_status(&tmp);
	else if (act == ACT_STOP)
		cmd_stop(&tmp);
	pause_screen();
	ui_enter();
}

int ui_main(struct cfg *c, const char *argv0) {
	int cursor = 0;
	int nrows = ACT_N + SET_N;
	char status[96] = "up and down move, left and right change the line";
	if (ui_enter() != 0) {
		fprintf(stderr, "carrier: the menu needs a terminal\n");
		return 1;
	}
	signal(SIGWINCH, on_winch);
	while (!g_stop) {
		int rows, cols, i, win, start, y = 3;
		char line[192], value[96], hint[96];
		term_size(&rows, &cols);
		win = rows - 5;
		if (win < 3)
			win = 3;
		start = 0;
		if (cursor >= start + win)
			start = cursor - win + 1;
		printf("\033[H\033[J");
		draw_line(1, 0, cols, " carrier by: gelaxiz");
		for (i = start; i < nrows && y < rows - 1; i++, y++) {
			if (i < ACT_N)
				snprintf(line, sizeof line, " %c %s", i == cursor ? '>' : ' ', act_name(i));
			else {
				set_value(c, i - ACT_N, value, sizeof value);
				snprintf(line, sizeof line, " %c %-12s %s", i == cursor ? '>' : ' ', set_label(i - ACT_N), value);
			}
			draw_line(y, i == cursor, cols, line);
		}
		hint_for(cursor, hint, sizeof hint);
		snprintf(line, sizeof line, " %s", hint);
		draw_line(rows - 1, 0, cols, " arrows move and change    enter runs or edits    q quits");
		draw_line(rows, 0, cols, line);
		fflush(stdout);
		{
			int key = read_key();
			if (ui_winch) {
				ui_winch = 0;
				continue;
			}
			if (key == KEY_NONE || key == KEY_ESC)
				continue;
			if (key == KEY_UP && cursor > 0)
				cursor--;
			else if (key == KEY_DOWN && cursor + 1 < nrows)
				cursor++;
			else if (key == 'q')
				break;
			else if ((key == KEY_LEFT || key == KEY_RIGHT) && cursor >= ACT_N) {
				adjust(c, cursor - ACT_N, key == KEY_RIGHT ? 1 : -1);
				if (save_config(c) == 0)
					snprintf(status, sizeof status, "saved");
				else
					snprintf(status, sizeof status, "could not save");
				(void)status;
			} else if (key == KEY_ENTER && cursor < ACT_N)
				do_action(c, cursor, argv0);
			else if (key == KEY_ENTER && set_text(cursor - ACT_N)) {
				if (edit_text(c, cursor - ACT_N) > 0)
					save_config(c);
			} else if (key == KEY_ENTER && cursor >= ACT_N)
				adjust(c, cursor - ACT_N, 1);
		}
	}
	signal(SIGWINCH, SIG_DFL);
	ui_restore();
	printf("carrier by: gelaxiz\n");
	return 0;
}
