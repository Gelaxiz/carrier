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
	SET_CLAMP, SET_MINUTES, SET_SUDO, SET_FORCE, SET_SOUNDS, SET_SOUND, SET_N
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
		return KEY_NONE;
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

static pid_t server_pid;

static int pid_ok(pid_t pid) {
	return pid > 1 && kill(pid, 0) == 0;
}

static void adopt_server(const struct cfg *c) {
	char path[576];
	FILE *f;
	int pid = 0;
	if (pid_ok(server_pid))
		return;
	server_pid = 0;
	note_path(c, "carrier.pid", path, sizeof path);
	f = fopen(path, "r");
	if (!f)
		return;
	if (fscanf(f, "%d", &pid) == 1 && pid_ok((pid_t)pid))
		server_pid = (pid_t)pid;
	fclose(f);
}

static char notice[180];
static int notice_kind;

static void set_notice(int kind, const char *text) {
	notice_kind = kind;
	snprintf(notice, sizeof notice, "%s", text);
}

static int capture_fn(void (*fn)(void *), void *arg, char *buf, size_t cap) {
	int sp[2], saved_out, saved_err, got = 0;
	if (pipe(sp) != 0)
		return -1;
	fflush(stdout);
	fflush(stderr);
	saved_out = dup(1);
	saved_err = dup(2);
	if (saved_out < 0 || saved_err < 0) {
		close(sp[0]);
		close(sp[1]);
		if (saved_out >= 0)
			close(saved_out);
		if (saved_err >= 0)
			close(saved_err);
		return -1;
	}
	dup2(sp[1], 1);
	dup2(sp[1], 2);
	close(sp[1]);
	fn(arg);
	fflush(stdout);
	fflush(stderr);
	dup2(saved_out, 1);
	dup2(saved_err, 2);
	close(saved_out);
	close(saved_err);
	while (got < (int)cap - 1) {
		ssize_t r = read(sp[0], buf + got, cap - 1 - (size_t)got);
		if (r <= 0)
			break;
		got += (int)r;
	}
	close(sp[0]);
	buf[got] = 0;
	return got;
}

static void show_box(int kind, const char *title, const char *body) {
	char copy[8192];
	char *lines[160];
	int nlines = 0, scroll = 0, key;
	const char *color = "\033[36m";
	const char *label = "Info";
	if (kind == 2) {
		color = "\033[31m";
		label = "Error";
	} else if (kind == 3) {
		color = "\033[32m";
		label = "OK";
	} else if (kind == 4) {
		color = "\033[33m";
		label = "Warning";
	}
	snprintf(copy, sizeof copy, "%s", body && body[0] ? body : "(no details)");
	{
		char *p = copy;
		lines[nlines++] = p;
		for (; *p && nlines < 160; p++) {
			if (*p == '\n') {
				*p = 0;
				if (p[1])
					lines[nlines++] = p + 1;
			}
		}
	}
	while (!g_stop) {
		int rows, cols, width, height, top, left, inner, y, i;
		char bar[160];
		term_size(&rows, &cols);
		width = cols - 4;
		if (width > 76)
			width = 76;
		if (width < 24)
			width = cols > 4 ? cols - 2 : cols;
		inner = nlines + 2;
		if (inner > rows - 4)
			inner = rows - 4;
		if (inner < 4)
			inner = 4;
		height = inner + 2;
		top = (rows - height) / 2;
		if (top < 1)
			top = 1;
		left = (cols - width) / 2;
		if (left < 1)
			left = 1;
		if (scroll > nlines - (inner - 2))
			scroll = nlines - (inner - 2);
		if (scroll < 0)
			scroll = 0;
		printf("\033[H\033[J");
		printf("\033[%d;%dH%s┌", top, left, color);
		snprintf(bar, sizeof bar, " %s: %s ", label, title);
		fwrite(bar, 1, strlen(bar) < (size_t)(width - 2) ? strlen(bar) : (size_t)(width - 2), stdout);
		for (i = (int)strlen(bar); i < width - 2; i++)
			fputs("\u2500", stdout);
		printf("┐\033[0m");
		for (y = 0; y < inner; y++) {
			const char *text = "";
			if (y == inner - 1)
				text = nlines > inner - 2 ? "up down scroll    enter closes" : "enter closes";
			else if (scroll + y < nlines)
				text = lines[scroll + y];
			printf("\033[%d;%dH%s│\033[0m ", top + 1 + y, left, color);
			fwrite(text, 1, strlen(text) < (size_t)(width - 3) ? strlen(text) : (size_t)(width - 3), stdout);
			printf("\033[%d;%dH%s│\033[0m", top + 1 + y, left + width - 1, color);
		}
		printf("\033[%d;%dH%s└", top + height - 1, left, color);
		for (i = 0; i < width - 2; i++)
			fputs("\u2500", stdout);
		printf("┘\033[0m");
		fflush(stdout);
		key = read_key();
		if (key == KEY_ENTER || key == 'q' || key == KEY_ESC)
			break;
		if (key == KEY_UP && scroll > 0)
			scroll--;
		if (key == KEY_DOWN)
			scroll++;
	}
}

static const char *act_name(int i) {
	static const char *names[] = {
		"Start", "Devices", "Windows setup", "Check", "Status"
	};
	return names[i];
}

static const char *set_label(int i) {
	static const char *names[] = {
		"device", "baud", "local-ip", "peer-ip", "dns1", "dns2",
		"mtu", "mru", "net", "auth", "user", "password",
		"asyncmap", "vj", "ccp", "bsdcomp", "deflate", "accomp", "pcomp",
		"echo", "idle", "flow", "phone", "debug", "persist",
		"clamp-mss", "max-minutes", "sudo", "force", "sounds", "sound-file"
	};
	return names[i];
}

static int set_text(int i) {
	return i == SET_DEVICE || i == SET_LOCAL || i == SET_PEER || i == SET_DNS1 ||
	       i == SET_DNS2 || i == SET_USER || i == SET_PASS || i == SET_MAP || i == SET_PHONE ||
	       i == SET_SOUND;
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
	case SET_FORCE: snprintf(out, n, "%s", c->force ? "yes" : "no"); break;
	case SET_SOUNDS: snprintf(out, n, "%s", c->sounds ? "on" : "off"); break;
	case SET_SOUND: {
		const char *p = c->sound_file[0] ? c->sound_file : "auto";
		size_t i, len = strlen(p);
		if (n == 0)
			break;
		if (len >= n)
			len = n - 1;
		for (i = 0; i < len; i++)
			out[i] = p[i];
		out[len] = 0;
		break;
	}
	default: snprintf(out, n, "?"); break;
	}
}

enum { RK_ACT, RK_HEAD, RK_SET, RK_DEF };

struct menu_row {
	int kind;
	int id;
	const char *head;
};

static const struct menu_row menu[] = {
	{RK_ACT, ACT_RUN, 0},
	{RK_ACT, ACT_DEVICES, 0},
	{RK_ACT, ACT_SETUP, 0},
	{RK_ACT, ACT_CHECK, 0},
	{RK_ACT, ACT_STATUS, 0},
	{RK_HEAD, 0, "Settings"},
	{RK_SET, SET_DEVICE, 0},
	{RK_SET, SET_NET, 0},
	{RK_SET, SET_DNS1, 0},
	{RK_SET, SET_SOUNDS, 0},
	{RK_HEAD, 0, "Advanced settings"},
	{RK_SET, SET_BAUD, 0},
	{RK_SET, SET_LOCAL, 0},
	{RK_SET, SET_PEER, 0},
	{RK_SET, SET_DNS2, 0},
	{RK_SET, SET_MTU, 0},
	{RK_SET, SET_MRU, 0},
	{RK_SET, SET_AUTH, 0},
	{RK_SET, SET_USER, 0},
	{RK_SET, SET_PASS, 0},
	{RK_SET, SET_MAP, 0},
	{RK_SET, SET_VJ, 0},
	{RK_SET, SET_CCP, 0},
	{RK_SET, SET_BSD, 0},
	{RK_SET, SET_DEFLATE, 0},
	{RK_SET, SET_ACCOMP, 0},
	{RK_SET, SET_PCOMP, 0},
	{RK_SET, SET_ECHO, 0},
	{RK_SET, SET_IDLE, 0},
	{RK_SET, SET_FLOW, 0},
	{RK_SET, SET_PHONE, 0},
	{RK_SET, SET_DEBUG, 0},
	{RK_SET, SET_PERSIST, 0},
	{RK_SET, SET_CLAMP, 0},
	{RK_SET, SET_MINUTES, 0},
	{RK_SET, SET_SUDO, 0},
	{RK_SET, SET_FORCE, 0},
	{RK_SET, SET_SOUND, 0},
	{RK_DEF, 0, 0},
};

static int menu_n(void) {
	return (int)(sizeof menu / sizeof menu[0]);
}

static int step_row(int cursor, int dir) {
	int i = cursor;
	int n = menu_n();
	do {
		i += dir;
		if (i < 0 || i >= n)
			return cursor;
	} while (menu[i].kind == RK_HEAD);
	return i;
}

static void hint_for(int cursor, char *out, size_t n) {
	const struct menu_row *row = &menu[cursor];
	if (row->kind == RK_ACT) {
		snprintf(out, n, "enter runs %s", act_name(row->id));
		return;
	}
	if (row->kind == RK_DEF) {
		snprintf(out, n, "enter restores the original settings");
		return;
	}
	if (row->id == SET_NET) {
		snprintf(out, n, "on shares this computer's internet");
		return;
	}
	if (row->id == SET_DNS1) {
		snprintf(out, n, "name server given to the caller");
		return;
	}
	if (row->id == SET_SOUNDS) {
		snprintf(out, n, "on writes dial beeps into the mp3");
		return;
	}
	if (row->id == SET_SOUND) {
		snprintf(out, n, "empty uses the existing beep file");
		return;
	}
	if (set_text(row->id))
		snprintf(out, n, "left and right change it, enter types a new value");
	else
		snprintf(out, n, "left and right change %s", set_label(row->id));
}

static void make_default(struct cfg *c) {
	char dir[512], path[576];
	snprintf(dir, sizeof dir, "%s", c->dir);
	snprintf(path, sizeof path, "%s", c->config_path);
	cfg_defaults(c);
	snprintf(c->dir, sizeof c->dir, "%s", dir);
	snprintf(c->config_path, sizeof c->config_path, "%s", path);
	if (save_config(c) == 0)
		set_notice(3, "Settings restored to defaults.");
	else
		set_notice(2, "Could not save the default settings.");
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
	else if (i == SET_SOUNDS)
		c->sounds = !c->sounds;
}

static int edit_text(struct cfg *c, int which) {
	char buf[512], before[512];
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
				set_notice(2, "That value was not accepted.");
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

struct act_job {
	struct cfg *c;
	int act;
	int rc;
};

static void act_job_run(void *v) {
	struct act_job *job = v;
	struct cfg tmp = *job->c;
	if (job->act == ACT_DEVICES)
		job->rc = list_devices();
	else if (job->act == ACT_SETUP) {
		print_setup(&tmp);
		job->rc = 0;
	} else if (job->act == ACT_CHECK)
		job->rc = cmd_check(&tmp);
	else if (job->act == ACT_STATUS) {
		cmd_status(&tmp);
		job->rc = 0;
	}
}

static int run_preflight(struct cfg *c, char *msg, size_t n) {
	struct cfg tmp = *c;
	char path[576];
	FILE *f;
	int pid = 0;
	if (resolve_device(&tmp) != 0) {
		snprintf(msg, n, "No USB serial device was found.\nPlug in the adapter or choose another device.");
		return -1;
	}
	if (cfg_ok(&tmp) != 0) {
		snprintf(msg, n, "The settings are not valid.\nCheck the addresses, DNS, and baud.");
		return -1;
	}
	if (!c->force && ppp_up()) {
		snprintf(msg, n, "ppp0 is already up.\nRefusing to start until that call is down.");
		return -1;
	}
	note_path(c, "carrier.pid", path, sizeof path);
	f = fopen(path, "r");
	if (f) {
		if (fscanf(f, "%d", &pid) == 1 && pid > 1 && kill(pid, 0) == 0) {
			snprintf(msg, n, "carrier is already answering as pid %d.", pid);
			fclose(f);
			return -1;
		}
		fclose(f);
	}
	return 0;
}

static void draw_at(int y, int x, int width, const char *text) {
	int n = (int)strlen(text);
	int i;
	if (width < 1)
		return;
	if (n > width)
		n = width;
	printf("\033[%d;%dH", y, x);
	fwrite(text, 1, (size_t)n, stdout);
	for (i = n; i < width; i++)
		putchar(' ');
}

static void log_tail(const char *path, char lines[][80], int max, int *count) {
	FILE *f;
	char chunk[4096];
	long sz;
	size_t n = 0;
	char *p;
	int total = 0;
	*count = 0;
	f = fopen(path, "r");
	if (!f)
		return;
	if (fseek(f, 0, SEEK_END) == 0) {
		sz = ftell(f);
		if (sz > (long)sizeof chunk - 1)
			fseek(f, sz - (long)sizeof chunk + 1, SEEK_SET);
		else
			fseek(f, 0, SEEK_SET);
	}
	n = fread(chunk, 1, sizeof chunk - 1, f);
	fclose(f);
	chunk[n] = 0;
	{
		char *scan = chunk;
		char *last = NULL;
		while (*scan) {
			char *nl = strchr(scan, '\n');
			if (nl)
				*nl = 0;
			if (strstr(scan, "port open"))
				last = scan;
			if (!nl) {
				if (last)
					p = last;
				else
					p = chunk;
				break;
			}
			if (last)
				p = last;
			scan = nl + 1;
			*nl = '\n';
		}
		if (!last)
			p = chunk;
	}
	while (*p && total < 200) {
		char *nl = strchr(p, '\n');
		if (nl)
			*nl = 0;
		if (strstr(p, "CCP terminated") || strstr(p, "Compression disabled")) {
			if (!nl)
				break;
			p = nl + 1;
			continue;
		}
		if (total >= max) {
			memmove(lines[0], lines[1], (size_t)(max - 1) * 80);
			snprintf(lines[max - 1], 80, "%.79s", p);
		} else {
			snprintf(lines[total], 80, "%.79s", p);
			total++;
		}
		if (!nl)
			break;
		p = nl + 1;
	}
	*count = total > max ? max : total;
}

static int iface_bytes(const char *iface, unsigned long long *rx, unsigned long long *tx) {
	FILE *f = fopen("/proc/net/dev", "r");
	char line[256];
	if (!f)
		return -1;
	while (fgets(line, sizeof line, f)) {
		char *colon = strchr(line, ':');
		char *name;
		if (!colon)
			continue;
		*colon = 0;
		name = line;
		while (*name == ' ')
			name++;
		if (strcmp(name, iface) != 0)
			continue;
		if (sscanf(colon + 1, "%llu %*u %*u %*u %*u %*u %*u %*u %llu", rx, tx) == 2) {
			fclose(f);
			return 0;
		}
	}
	fclose(f);
	return -1;
}

static void read_state(const struct cfg *c, char *out, size_t n) {
	char path[576], peer[32];
	FILE *f;
	if (ppp_up() && peer_of_ppp(peer, sizeof peer) == 0) {
		snprintf(out, n, "up  %s", peer);
		return;
	}
	note_path(c, "carrier.state", path, sizeof path);
	f = fopen(path, "r");
	if (!f) {
		snprintf(out, n, "starting");
		return;
	}
	if (!fgets(out, (int)n, f))
		snprintf(out, n, "starting");
	fclose(f);
	trim(out);
}

static void draw_server(const struct cfg *c, int rows, int left, int width) {
	char lines[24][80];
	char path[576], state[64], value[160];
	int count = 0, y, i;
	unsigned long long rx = 0, tx = 0;
	const char *state_color = "\033[33m";
	read_state(c, state, sizeof state);
	if (!strncmp(state, "up", 2))
		state_color = "\033[32m";
	else if (!strcmp(state, "stopped"))
		state_color = "\033[31m";
	note_path(c, "carrier.log", path, sizeof path);
	log_tail(path, lines, 24, &count);
	for (y = 1; y <= rows; y++)
		draw_at(y, left, width, "");
	printf("\033[1;%dH\033[36m\u2502\033[0m", left);
	draw_at(1, left + 1, width - 1, "");
	printf("\033[1;%dH\033[1;36m server\033[0m", left + 2);
	snprintf(value, sizeof value, "state   %s%s\033[0m", state_color, state);
	printf("\033[3;%dH", left + 2);
	fwrite(value, 1, strlen(value) < (size_t)(width - 3) ? strlen(value) : (size_t)(width - 3), stdout);
	snprintf(value, sizeof value, "device  %.64s", c->device);
	draw_at(4, left + 2, width - 3, value);
	snprintf(value, sizeof value, "link    %s -> %s", c->local_ip, c->peer_ip);
	draw_at(5, left + 2, width - 3, value);
	snprintf(value, sizeof value, "dns     %s  %s", c->dns1, c->dns2);
	draw_at(6, left + 2, width - 3, value);
	snprintf(value, sizeof value, "internet %s   baud %d", c->net_full ? "on" : "off", c->baud);
	draw_at(7, left + 2, width - 3, value);
	if (iface_bytes("ppp0", &rx, &tx) == 0)
		snprintf(value, sizeof value, "rx %llu   tx %llu", rx, tx);
	else
		snprintf(value, sizeof value, "rx --   tx --");
	draw_at(8, left + 2, width - 3, value);
	draw_at(9, left + 2, width - 3, "\033[2mlog\033[0m");
	for (i = 0, y = 10; y <= rows && i < count; i++, y++)
		draw_at(y, left + 2, width - 3, lines[i]);
}

static void stop_server(pid_t pid) {
	int i, status = 0;
	if (pid <= 0)
		return;
	if (kill(-pid, SIGTERM) != 0)
		kill(pid, SIGTERM);
	for (i = 0; i < 20; i++) {
		if (waitpid(pid, &status, WNOHANG) == pid)
			return;
		poll(&(struct pollfd){.fd = 0, .events = 0}, 1, 50);
	}
	if (kill(-pid, SIGKILL) != 0)
		kill(pid, SIGKILL);
	waitpid(pid, &status, 0);
}

static int run_panel(struct cfg *c, const char *argv0) {
	char *av[8];
	char logpath[576];
	int n = 0;
	pid_t pid;
	av[n++] = (char *)argv0;
	av[n++] = "run";
	av[n++] = "--config";
	av[n++] = c->config_path;
	av[n++] = "--dir";
	av[n++] = c->dir;
	if (c->force)
		av[n++] = "--force";
	av[n] = NULL;
	note_path(c, "carrier.log", logpath, sizeof logpath);
	{
		int wiped = open(logpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (wiped >= 0)
			close(wiped);
	}
	pid = fork();
	if (pid < 0) {
		show_box(2, "Start", "Could not start the server.");
		return 1;
	}
	if (pid == 0) {
		char exe[512];
		ssize_t elen;
		int fd;
		setsid();
		signal(SIGINT, SIG_DFL);
		signal(SIGTERM, SIG_DFL);
		signal(SIGWINCH, SIG_DFL);
		signal(SIGPIPE, SIG_IGN);
		elen = readlink("/proc/self/exe", exe, sizeof exe - 1);
		if (elen > 0) {
			exe[elen] = 0;
			av[0] = exe;
		}
		fd = open(logpath, O_WRONLY | O_CREAT | O_APPEND, 0644);
		if (fd >= 0) {
			dup2(fd, 1);
			dup2(fd, 2);
			if (fd > 2)
				close(fd);
		}
		execv(av[0], av);
		_exit(127);
	}
	server_pid = pid;
	set_notice(3, "Server is on the right. q stops it.");
	return 0;
}

static void run_action(struct cfg *c, const char *argv0) {
	char msg[240];
	char *av[12];
	int n = 0;
	if (run_preflight(c, msg, sizeof msg) != 0) {
		show_box(2, "Start", msg);
		return;
	}
	if (save_config(c) != 0) {
		show_box(2, "Start", "Could not save carrier.conf.");
		return;
	}
	if (geteuid() != 0 && c->sudo_auto) {
		ui_restore();
		av[n++] = "sudo";
		av[n++] = "--";
		av[n++] = (char *)argv0;
		av[n++] = "ui";
		av[n++] = "--start";
		av[n++] = "--config";
		av[n++] = c->config_path;
		av[n++] = "--dir";
		av[n++] = c->dir;
		if (c->force)
			av[n++] = "--force";
		av[n] = NULL;
		execvp("sudo", av);
		perror("sudo");
		ui_enter();
		show_box(2, "Start", "sudo did not start.");
		return;
	}
	run_panel(c, argv0);
}

static void do_action(struct cfg *c, int act, const char *argv0) {
	struct act_job job = {.c = c, .act = act, .rc = 0};
	char buf[8192];
	int kind;
	if (act == ACT_RUN) {
		run_action(c, argv0);
		return;
	}
	if (capture_fn(act_job_run, &job, buf, sizeof buf) < 0) {
		show_box(2, act_name(act), "Could not collect the result.");
		return;
	}
	kind = 1;
	if (job.rc != 0 || strstr(buf, "missing") || strstr(buf, "cannot") || strstr(buf, "not found"))
		kind = 2;
	else if (strstr(buf, "no USB"))
		kind = 4;
	else if (job.act == ACT_CHECK)
		kind = 3;
	show_box(kind, act_name(act), buf);
}

int ui_main(struct cfg *c, const char *argv0) {
	int cursor = 0;
	int nrows = menu_n();
	if (ui_enter() != 0) {
		fprintf(stderr, "carrier: the menu needs a terminal\n");
		return 1;
	}
	signal(SIGWINCH, on_winch);
	adopt_server(c);
	if (c->start_now) {
		c->start_now = 0;
		run_action(c, argv0);
	}
	while (!g_stop) {
		int rows, cols, i, win, start, y = 3, pane, leftw, split;
		char line[192], value[96], hint[96];
		int st = 0;
		term_size(&rows, &cols);
		if (server_pid && waitpid(server_pid, &st, WNOHANG) == server_pid)
			server_pid = 0;
		adopt_server(c);
		pane = pid_ok(server_pid) && cols >= 70;
		split = pane ? cols / 2 : cols;
		leftw = pane ? split - 1 : cols;
		win = rows - 5;
		if (win < 3)
			win = 3;
		start = 0;
		if (cursor >= start + win)
			start = cursor - win + 1;
		printf("\033[H\033[J");
		printf("\033[1;1H\033[1;36m carrier\033[0m by: gelaxiz");
		if (!pane)
			printf("\033[K");
		if (notice_kind) {
			const char *nc = notice_kind == 2 ? "\033[41;37m" : notice_kind == 3 ? "\033[42;30m" : "\033[44;37m";
			printf("\033[2;1H%s %s \033[0m\033[K", nc, notice);
		}
		for (i = start; i < nrows && y < rows - 1; i++, y++) {
			const struct menu_row *row = &menu[i];
			if (row->kind == RK_HEAD) {
				snprintf(line, sizeof line, " \033[1;36m%s\033[0m", row->head);
				draw_line(y, 0, cols, line);
				continue;
			}
			if (row->kind == RK_ACT)
				snprintf(line, sizeof line, " %c %s", i == cursor ? '>' : ' ', act_name(row->id));
			else if (row->kind == RK_DEF)
				snprintf(line, sizeof line, " %c Make default", i == cursor ? '>' : ' ');
			else {
				int si = row->id;
				const char *label = set_label(si);
				const char *vc = "";
				set_value(c, si, value, sizeof value);
				if (si == SET_NET) {
					label = "internet";
					snprintf(value, sizeof value, "%s", c->net_full ? "on" : "off");
					if (i != cursor)
						vc = c->net_full ? "\033[32m" : "\033[33m";
				} else if (si == SET_DNS1)
					label = "dns";
				else if (si == SET_SOUNDS) {
					label = "sounds";
					snprintf(value, sizeof value, "%s", c->sounds ? "on" : "off");
					if (i != cursor && c->sounds)
						vc = "\033[32m";
				}
				else if (si == SET_DEVICE && i != cursor)
					vc = "\033[36m";
				snprintf(line, sizeof line, " %c %-12s %s%s\033[0m", i == cursor ? '>' : ' ', label, vc, value);
			}
			if (pane)
				draw_at(y, 1, leftw, line);
			else
				draw_line(y, i == cursor, cols, line);
		}
		hint_for(cursor, hint, sizeof hint);
		snprintf(line, sizeof line, " %s", hint);
		if (pane) {
			draw_at(rows - 1, 1, leftw, " arrows move    enter runs    q stops the server");
			draw_at(rows, 1, leftw, line);
			draw_server(c, rows, split + 1, cols - split);
		} else {
			printf("\033[%d;1H\033[2m arrows move and change    enter runs or edits    q quits\033[0m\033[K", rows - 1);
			draw_line(rows, 0, cols, line);
		}
		fflush(stdout);
		{
			int key = read_key();
			if (ui_winch) {
				ui_winch = 0;
				continue;
			}
			if (key == KEY_NONE || key == KEY_ESC)
				continue;
			if (key == KEY_UP)
				cursor = step_row(cursor, -1);
			else if (key == KEY_DOWN)
				cursor = step_row(cursor, 1);
			else if (key == 'q' || key == 'Q') {
				adopt_server(c);
				if (pid_ok(server_pid)) {
					stop_server(server_pid);
					server_pid = 0;
					set_notice(3, "Server stopped. Press q again to quit.");
				} else
					break;
			}
			else if ((key == KEY_LEFT || key == KEY_RIGHT) && menu[cursor].kind == RK_SET) {
				adjust(c, menu[cursor].id, key == KEY_RIGHT ? 1 : -1);
				if (menu[cursor].id == SET_DNS1)
					snprintf(c->dns2, sizeof c->dns2, "%s", c->dns1);
				if (save_config(c) == 0) {
					if (menu[cursor].id == SET_SOUNDS)
						set_notice(c->sounds ? 3 : 1, c->sounds ? "Saved. The next call writes dial beeps into the mp3." : "Saved. The mp3 is left alone.");
					else
						set_notice(3, "Saved.");
				} else
					set_notice(2, "Could not save the settings.");
			} else if (key == KEY_ENTER && menu[cursor].kind == RK_ACT)
				do_action(c, menu[cursor].id, argv0);
			else if (key == KEY_ENTER && menu[cursor].kind == RK_DEF)
				make_default(c);
			else if (key == KEY_ENTER && menu[cursor].kind == RK_SET && set_text(menu[cursor].id)) {
				if (edit_text(c, menu[cursor].id) > 0) {
					if (menu[cursor].id == SET_DNS1)
						snprintf(c->dns2, sizeof c->dns2, "%s", c->dns1);
					save_config(c);
					set_notice(3, "Saved.");
				}
			} else if (key == KEY_ENTER && menu[cursor].kind == RK_SET) {
				adjust(c, menu[cursor].id, 1);
				save_config(c);
				set_notice(3, "Saved.");
			}
		}
	}
	signal(SIGWINCH, SIG_DFL);
	ui_restore();
	printf("carrier by: gelaxiz\n");
	return 0;
}
