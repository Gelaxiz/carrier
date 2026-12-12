#include "carrier.h"

volatile sig_atomic_t g_stop;

void on_signal(int sig) {
	(void)sig;
	g_stop = 1;
}

void trim(char *s) {
	char *e;
	while (*s && isspace((unsigned char)*s))
		memmove(s, s + 1, strlen(s));
	e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		*--e = 0;
}

int exe_dir(char *out, size_t n) {
	char path[512], *slash;
	ssize_t k = readlink("/proc/self/exe", path, sizeof path - 1);
	if (k < 0)
		return -1;
	path[k] = 0;
	slash = strrchr(path, '/');
	if (!slash)
		return -1;
	*slash = 0;
	if (strlen(path) >= n)
		return -1;
	snprintf(out, n, "%s", path);
	return 0;
}

void path_join(char *out, size_t n, const char *dir, const char *name) {
	snprintf(out, n, "%s/%s", dir, name);
}

void note_path(const struct cfg *c, const char *name, char *out, size_t n) {
	path_join(out, n, c->dir, name);
}

FILE *g_log;

void note(const char *s) {
	time_t now = time(NULL);
	struct tm tm;
	char ts[32];
	localtime_r(&now, &tm);
	strftime(ts, sizeof ts, "%H:%M:%S", &tm);
	if (g_log) {
		fprintf(g_log, "%s %s\n", ts, s);
		fflush(g_log);
		return;
	}
	fprintf(stderr, "%s %s\n", ts, s);
}
