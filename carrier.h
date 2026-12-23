#ifndef CARRIER_H
#define CARRIER_H
#define _GNU_SOURCE

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

struct cfg {
	char device[128];
	int baud;
	char local_ip[32];
	char peer_ip[32];
	char dns1[32];
	char dns2[32];
	int mtu;
	int mru;
	int net_full;
	int auth_pap;
	char user[64];
	char password[64];
	char asyncmap[32];
	int vj;
	int ccp;
	int bsdcomp;
	int deflate;
	int accomp;
	int pcomp;
	int echo;
	int idle;
	int crtscts;
	char phone[32];
	int debug;
	int persist;
	int clamp_mss;
	int max_minutes;
	int sudo_auto;
	int sounds;
	char sound_file[512];
	char dir[512];
	char config_path[576];
	int force;
	int start_now;
};

extern volatile sig_atomic_t g_stop;
extern FILE *g_log;

void on_signal(int sig);
void trim(char *s);
int exe_dir(char *out, size_t n);
void path_join(char *out, size_t n, const char *dir, const char *name);
void note_path(const struct cfg *c, const char *name, char *out, size_t n);
void note(const char *s);

void cfg_defaults(struct cfg *c);
int apply_key(struct cfg *c, const char *key, const char *val);
int load_config(struct cfg *c, const char *path);
int save_config(const struct cfg *c);
int cfg_ok(const struct cfg *c);
void print_config(const struct cfg *c);

int list_devices(void);
int device_names(char names[][32], int cap);
int resolve_device(struct cfg *c);

int open_port(const char *path, int baud);
int open_pty(char *slave, size_t slen, int baud);

pid_t start_ppp(const struct cfg *c, const char *slave, int portfd, int master);

int ppp_up(void);
int peer_of_ppp(char *out, size_t n);
void rules_clear(const struct cfg *c);
int nat_apply(const struct cfg *c, const char *peer);
void write_state(const struct cfg *c, const char *state);

void print_setup(const struct cfg *c);
void print_help(void);
void dry_ppp(const struct cfg *c);
int cmd_status(const struct cfg *c);
int cmd_stop(const struct cfg *c);
int cmd_check(struct cfg *c);
int cmd_run(struct cfg *c, int argc, char **argv);
int serve(struct cfg *c, int port, int test);
int self_test(struct cfg *c);
int ui_main(struct cfg *c, const char *argv0);
int sound_fill(int16_t *d, int cap);
int sound_check(void);
int sound_target(const struct cfg *c, char *out, size_t n);
int sound_deliver(const char *path);
void sound_on_connect(const struct cfg *c);

#endif
