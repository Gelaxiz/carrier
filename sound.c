#include "carrier.h"
#include <sys/file.h>

enum { SOUND_RATE = 8000, SOUND_CAP = 48000, SOUND_MAX = 1500000 };

static int isin(unsigned phase) {
	unsigned q = phase >> 14;
	unsigned x = phase & 16383;
	unsigned num, y;
	if (q & 1)
		x = 16383 - x;
	num = x * (16383 - x);
	y = (unsigned)((unsigned long long)num * 80000ull / (200000000ull + num));
	if (y > 32767)
		y = 32767;
	if (q & 2)
		return -(int)y;
	return (int)y;
}

static void add_tone(int16_t *s, int n, int freq, int amp) {
	unsigned phase = 0;
	unsigned step = (unsigned)(((unsigned long)freq << 16) / SOUND_RATE);
	int ramp = SOUND_RATE / 200;
	int i;
	if (ramp < 1)
		ramp = 1;
	for (i = 0; i < n; i++) {
		int v = (isin(phase) * amp) / 32767;
		int e = i < ramp ? i : (n - 1 - i < ramp ? n - 1 - i : ramp);
		int cur;
		if (e < ramp)
			v = v * e / ramp;
		cur = (int)s[i] + v;
		if (cur > 32767)
			cur = 32767;
		if (cur < -32768)
			cur = -32768;
		s[i] = (int16_t)cur;
		phase = (phase + step) & 65535;
	}
}

static void add_noise(int16_t *s, int n, int amp) {
	unsigned x = 0xA5A5u;
	int i;
	for (i = 0; i < n; i++) {
		int cur;
		x = x * 1664525u + 1013904223u;
		cur = (int)s[i] + ((int)(short)(x >> 16) * amp) / 32767;
		if (cur > 32767)
			cur = 32767;
		if (cur < -32768)
			cur = -32768;
		s[i] = (int16_t)cur;
	}
}

static int ms(int t) {
	return t * SOUND_RATE / 1000;
}

static void tone_at(int16_t *d, int total, int start, int len, int freq, int amp) {
	if (start < 0 || len <= 0 || start >= total)
		return;
	if (start + len > total)
		len = total - start;
	add_tone(d + start, len, freq, amp);
}

int sound_fill(int16_t *d, int cap) {
	int n = ms(4300);
	int t, i, left, slice, freq, dir;
	if (cap < n)
		return -1;
	memset(d, 0, (size_t)n * sizeof *d);
	tone_at(d, n, 0, ms(550), 425, 9000);
	t = ms(700);
	tone_at(d, n, t, ms(90), 697, 7000);
	tone_at(d, n, t, ms(90), 1209, 7000);
	t += ms(160);
	tone_at(d, n, t, ms(90), 941, 7000);
	tone_at(d, n, t, ms(90), 1336, 7000);
	t += ms(160);
	tone_at(d, n, t, ms(90), 941, 7000);
	tone_at(d, n, t, ms(90), 1336, 7000);
	t += ms(280);
	tone_at(d, n, t, ms(480), 425, 11000);
	t += ms(700);
	tone_at(d, n, t, ms(360), 2100, 10000);
	t += ms(400);
	left = n - t;
	slice = ms(30);
	freq = 700;
	dir = 90;
	for (i = 0; i + slice <= left; i += slice) {
		tone_at(d, n, t + i, slice, freq, 8000);
		freq += dir;
		if (freq > 2600)
			dir = -90;
		if (freq < 500)
			dir = 90;
	}
	if (left > 0)
		add_noise(d + t, left, 1800);
	return n;
}

int sound_check(void) {
	int16_t *d;
	int n, i, peak = 0, crosses = 0;
	d = malloc((size_t)SOUND_CAP * sizeof *d);
	if (!d)
		return -1;
	n = sound_fill(d, SOUND_CAP);
	if (n < SOUND_RATE || n > SOUND_CAP) {
		free(d);
		return -1;
	}
	for (i = 1; i < n; i++) {
		int a = d[i] < 0 ? -d[i] : d[i];
		if (a > peak)
			peak = a;
		if ((d[i] >= 0 && d[i - 1] < 0) || (d[i] < 0 && d[i - 1] >= 0))
			crosses++;
	}
	free(d);
	if (peak < 2000 || crosses < 200)
		return -1;
	return 0;
}

int sound_target(const struct cfg *c, char *out, size_t n) {
	struct stat st;
	const char *home;
	if (c->sound_file[0]) {
		if (c->sound_file[0] == '-')
			return -1;
		if (c->sound_file[0] == '/')
			snprintf(out, n, "%s", c->sound_file);
		else if (c->dir[0])
			path_join(out, n, c->dir, c->sound_file);
		else
			snprintf(out, n, "%s", c->sound_file);
		return out[0] ? 0 : -1;
	}
	home = getenv("HOME");
	if (home && home[0]) {
		char try[512];
		snprintf(try, sizeof try, "%s/Työpöytä/modeemi.mp3", home);
		if (stat(try, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
			snprintf(out, n, "%s", try);
			return 0;
		}
		snprintf(try, sizeof try, "%s/Desktop/modeemi.mp3", home);
		if (stat(try, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
			snprintf(out, n, "%s", try);
			return 0;
		}
	}
	if (c->dir[0]) {
		path_join(out, n, c->dir, "modeemi.mp3");
		return 0;
	}
	return -1;
}

static int run_ffmpeg(char *const argv[]) {
	pid_t p;
	int st, dn;
	p = fork();
	if (p < 0)
		return -1;
	if (p == 0) {
		dn = open("/dev/null", O_RDWR);
		if (dn >= 0) {
			dup2(dn, 0);
			dup2(dn, 1);
			dup2(dn, 2);
			if (dn > 2)
				close(dn);
		}
		execv("/usr/bin/ffmpeg", argv);
		_exit(127);
	}
	if (waitpid(p, &st, 0) != p)
		return -1;
	return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
}

static int encode_raw(const char *raw, const char *mp3) {
	char *argv[] = {
		"ffmpeg", "-y", "-f", "s16le", "-ar", "8000", "-ac", "1", "-i", (char *)raw,
		"-codec:a", "libmp3lame", "-q:a", "7", "-f", "mp3", (char *)mp3, NULL
	};
	return run_ffmpeg(argv);
}

static int concat_mp3(const char *old, const char *neu, const char *out) {
	char *argv[] = {
		"ffmpeg", "-y", "-i", (char *)old, "-i", (char *)neu,
		"-filter_complex", "[0:a][1:a]concat=n=2:v=0:a=1",
		"-c:a", "libmp3lame", "-q:a", "7", "-f", "mp3", (char *)out, NULL
	};
	return run_ffmpeg(argv);
}

static int copy_file(const char *src, const char *dst) {
	int in, out;
	char buf[4096];
	ssize_t n;
	in = open(src, O_RDONLY);
	out = open(dst, O_CREAT | O_TRUNC | O_WRONLY, 0644);
	if (in < 0 || out < 0) {
		if (in >= 0)
			close(in);
		if (out >= 0)
			close(out);
		return -1;
	}
	while ((n = read(in, buf, sizeof buf)) > 0) {
		char *p = buf;
		while (n > 0) {
			ssize_t w = write(out, p, (size_t)n);
			if (w < 0) {
				close(in);
				close(out);
				return -1;
			}
			p += w;
			n -= w;
		}
	}
	close(in);
	if (close(out) != 0 || n < 0)
		return -1;
	return 0;
}

int sound_deliver(const char *dest) {
	int16_t *pcm = NULL;
	char raw[80], clip[80], tmp[576];
	int n, fd = -1, lk = -1, rc = -1;
	struct stat st;
	int existed = 0;
	uid_t uid = 0;
	gid_t gid = 0;
	mode_t mode = 0644;
	if (!dest || !dest[0] || dest[0] == '-')
		return -1;
	snprintf(raw, sizeof raw, "/tmp/carrier-sound-%d.raw", (int)getpid());
	snprintf(clip, sizeof clip, "/tmp/carrier-sound-%d.mp3", (int)getpid());
	snprintf(tmp, sizeof tmp, "%s.carrier-new", dest);
	pcm = malloc((size_t)SOUND_CAP * sizeof *pcm);
	if (!pcm)
		return -1;
	n = sound_fill(pcm, SOUND_CAP);
	if (n < SOUND_RATE)
		goto done;
	fd = open(raw, O_CREAT | O_TRUNC | O_WRONLY, 0644);
	if (fd < 0)
		goto done;
	{
		unsigned char *p = (unsigned char *)pcm;
		size_t left = (size_t)n * sizeof *pcm;
		while (left) {
			ssize_t w = write(fd, p, left);
			if (w < 0)
				goto done;
			p += w;
			left -= (size_t)w;
		}
	}
	if (close(fd) != 0) {
		fd = -1;
		goto done;
	}
	fd = -1;
	if (encode_raw(raw, clip) != 0)
		goto done;
	if (stat(dest, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
		existed = 1;
		uid = st.st_uid;
		gid = st.st_gid;
		mode = st.st_mode;
		lk = open(dest, O_RDWR);
		if (lk >= 0)
			flock(lk, LOCK_EX);
		if ((off_t)st.st_size < SOUND_MAX && concat_mp3(dest, clip, tmp) == 0) {
			struct stat ns;
			if (stat(tmp, &ns) == 0 && ns.st_size > st.st_size && rename(tmp, dest) == 0)
				rc = 0;
		}
		if (rc != 0)
			unlink(tmp);
	} else if (copy_file(clip, tmp) == 0 && rename(tmp, dest) == 0) {
		rc = 0;
	}
	if (rc == 0) {
		chmod(dest, existed ? mode : 0644);
		if (existed)
			chown(dest, uid, gid);
	}
done:
	if (fd >= 0)
		close(fd);
	if (lk >= 0)
		close(lk);
	unlink(raw);
	unlink(clip);
	unlink(tmp);
	free(pcm);
	return rc;
}

static void sound_log(const struct cfg *c, const char *msg) {
	char path[512];
	int fd;
	char line[160];
	time_t now = time(NULL);
	struct tm tm;
	char ts[32];
	if (!c->dir[0])
		return;
	note_path(c, "carrier.log", path, sizeof path);
	fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (fd < 0)
		return;
	localtime_r(&now, &tm);
	strftime(ts, sizeof ts, "%H:%M:%S", &tm);
	snprintf(line, sizeof line, "%s %s\n", ts, msg);
	{
		size_t n = strlen(line);
		const char *p = line;
		while (n) {
			ssize_t w = write(fd, p, n);
			if (w < 0)
				break;
			p += w;
			n -= (size_t)w;
		}
	}
	close(fd);
}

void sound_on_connect(const struct cfg *c) {
	pid_t mid;
	if (!c->sounds)
		return;
	note("dial sound");
	mid = fork();
	if (mid < 0) {
		note("dial sound failed");
		return;
	}
	if (mid == 0) {
		pid_t worker = fork();
		if (worker == 0) {
			char path[512];
			int i, dn;
			dn = open("/dev/null", O_RDWR);
			if (dn >= 0) {
				dup2(dn, 0);
				dup2(dn, 1);
				dup2(dn, 2);
				if (dn > 2)
					close(dn);
			}
			for (i = 3; i < 256; i++)
				close(i);
			if (sound_target(c, path, sizeof path) != 0 || sound_deliver(path) != 0)
				sound_log(c, "dial sound failed");
			else
				sound_log(c, "dial sound written");
			_exit(0);
		}
		_exit(0);
	}
	waitpid(mid, NULL, 0);
}
