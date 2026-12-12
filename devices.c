#include "carrier.h"

static int usb_id(const char *tty, char *id, size_t idn, char *product, size_t pn) {
	char link[480], path[512];
	snprintf(path, sizeof path, "/sys/class/tty/%s/device", tty);
	if (!realpath(path, link))
		return -1;
	for (int i = 0; i < 6; i++) {
		char vend[512], prod[512], name[512];
		FILE *f;
		snprintf(vend, sizeof vend, "%s/idVendor", link);
		f = fopen(vend, "r");
		if (f) {
			char v[16] = "", p[16] = "";
			if (fgets(v, sizeof v, f))
				trim(v);
			fclose(f);
			snprintf(prod, sizeof prod, "%s/idProduct", link);
			f = fopen(prod, "r");
			if (f) {
				if (fgets(p, sizeof p, f))
					trim(p);
				fclose(f);
			}
			snprintf(id, idn, "%s:%s", v, p);
			snprintf(name, sizeof name, "%s/product", link);
			f = fopen(name, "r");
			if (f) {
				if (fgets(product, pn, f))
					trim(product);
				fclose(f);
			} else
				product[0] = 0;
			return 0;
		}
		char *slash = strrchr(link, '/');
		if (!slash || slash == link)
			break;
		*slash = 0;
	}
	return -1;
}

static int name_cmp(const void *a, const void *b) {
	return strcmp((const char *)a, (const char *)b);
}

int device_names(char names[][32], int cap) {
	DIR *d = opendir("/sys/class/tty");
	struct dirent *e;
	int n = 0;
	if (!d || cap < 1)
		return 0;
	while ((e = readdir(d))) {
		if (strncmp(e->d_name, "ttyUSB", 6) && strncmp(e->d_name, "ttyACM", 6))
			continue;
		if (strlen(e->d_name) >= 32 || n >= cap)
			continue;
		snprintf(names[n], 32, "%s", e->d_name);
		n++;
	}
	closedir(d);
	if (n > 1)
		qsort(names, (size_t)n, 32, name_cmp);
	return n;
}

int list_devices(void) {
	DIR *d = opendir("/sys/class/tty");
	struct dirent *e;
	int count = 0;
	if (!d) {
		fprintf(stderr, "carrier: cannot list serial devices\n");
		return 1;
	}
	printf("index  device        usb id      name\n");
	while ((e = readdir(d))) {
		char id[32] = "-", product[128] = "";
		if (strncmp(e->d_name, "ttyUSB", 6) && strncmp(e->d_name, "ttyACM", 6))
			continue;
		if (usb_id(e->d_name, id, sizeof id, product, sizeof product) != 0) {
			snprintf(id, sizeof id, "-");
			product[0] = 0;
		}
		printf("%-6d /dev/%-10s %-11s %s\n", count, e->d_name, id, product);
		count++;
	}
	closedir(d);
	if (!count)
		printf("no USB serial device found\n");
	return 0;
}

int resolve_device(struct cfg *c) {
	char chosen[160] = "";
	if (strcmp(c->device, "auto") && c->device[0] != '/' && strncmp(c->device, "tty", 3)) {
		/* index or usb id */
	}
	if (!strcmp(c->device, "auto") || isdigit((unsigned char)c->device[0]) || strchr(c->device, ':')) {
		DIR *d = opendir("/sys/class/tty");
		struct dirent *e;
		int index = 0, want = -1;
		char want_id[128] = "";
		if (!d)
			return -1;
		if (isdigit((unsigned char)c->device[0]) && !strchr(c->device, ':'))
			want = atoi(c->device);
		else if (strchr(c->device, ':'))
			snprintf(want_id, sizeof want_id, "%s", c->device);
		while ((e = readdir(d))) {
			char id[32], product[128];
			char name[32];
			if (strncmp(e->d_name, "ttyUSB", 6) && strncmp(e->d_name, "ttyACM", 6))
				continue;
			if (strlen(e->d_name) >= sizeof name)
				continue;
			snprintf(name, sizeof name, "%s", e->d_name);
			id[0] = 0;
			usb_id(name, id, sizeof id, product, sizeof product);
			if (want >= 0 && index == want)
				snprintf(chosen, sizeof chosen, "/dev/%s", name);
			if (want_id[0] && !strcmp(id, want_id) && !chosen[0])
				snprintf(chosen, sizeof chosen, "/dev/%s", name);
			if (!strcmp(c->device, "auto") && !chosen[0])
				snprintf(chosen, sizeof chosen, "/dev/%s", name);
			index++;
		}
		closedir(d);
		if (!strcmp(c->device, "auto") && index > 1 && want < 0 && !strchr(c->device, ':')) {
			fprintf(stderr, "carrier: more than one USB serial device. Run: carrier devices\n");
			return -1;
		}
		if (!chosen[0]) {
			fprintf(stderr, "carrier: USB serial device not found\n");
			return -1;
		}
		if (strlen(chosen) >= sizeof c->device)
			return -1;
		memcpy(c->device, chosen, strlen(chosen) + 1);
		return 0;
	}
	if (strncmp(c->device, "/dev/", 5)) {
		char tmp[160];
		if (strlen(c->device) > 64)
			return -1;
		snprintf(tmp, sizeof tmp, "/dev/%s", c->device);
		memcpy(c->device, tmp, strlen(tmp) + 1);
	}
	if (access(c->device, F_OK) != 0) {
		fprintf(stderr, "carrier: %s does not exist\n", c->device);
		return -1;
	}
	return 0;
}
