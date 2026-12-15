#include <fcntl.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <termios.h>
#include <unistd.h>

#ifndef PORT_GLOB
#define PORT_GLOB "/dev/serial/by-id/usb-ZMK_Project_Sweep_*-if03"
#endif
#define MARKER "kb-battery "
#define BLOCK_SIGNAL "7"
/* Peripheral slot of the left half on the dongle; set to 1 if the halves show swapped. */
#define LEFT_SLOT 0

static char cache[256];
static int levels[2] = {-1, -1};

static void refresh(void) {
	system("pkill -RTMIN+" BLOCK_SIGNAL " dwmblocks");
}

static void writelevels(void) {
	char tmp[272];
	snprintf(tmp, sizeof(tmp), "%s.tmp", cache);
	FILE *f = fopen(tmp, "w");
	if (!f) return;
	fprintf(f, "%d %d\n", levels[LEFT_SLOT], levels[!LEFT_SLOT]);
	fclose(f);
	rename(tmp, cache);
	refresh();
}

static int openport(void) {
	glob_t g;
	int fd = -1;
	if (glob(PORT_GLOB, 0, NULL, &g) == 0) {
		fd = open(g.gl_pathv[0], O_RDONLY | O_NOCTTY);
		globfree(&g);
	}
	if (fd < 0) return -1;

	struct termios t;
	if (tcgetattr(fd, &t) == 0) {
		cfmakeraw(&t);
		tcsetattr(fd, TCSANOW, &t);
	}
	return fd;
}

static void parseline(char *line) {
	char *m = strstr(line, MARKER);
	int slot, lvl;
	if (!m || sscanf(m, MARKER "%d %d", &slot, &lvl) != 2) return;
	if (slot < 0 || slot > 1 || lvl < 0 || lvl > 100) return;
	levels[slot] = lvl;
	writelevels();
}

static void watch(void) {
	char line[512], buf[256];
	for (;;) {
		int fd = openport();
		if (fd < 0) {
			sleep(5);
			continue;
		}

		size_t len = 0;
		ssize_t n;
		while ((n = read(fd, buf, sizeof(buf))) > 0) {
			for (ssize_t i = 0; i < n; i++) {
				if (buf[i] != '\n') {
					if (len < sizeof(line) - 1) line[len++] = buf[i];
					continue;
				}
				line[len] = '\0';
				len = 0;
				parseline(line);
			}
		}

		close(fd);
		levels[0] = levels[1] = -1;
		if (unlink(cache) == 0) refresh();
		sleep(1);
	}
}

/* The watcher holds the lock for its whole life, so a successful lock means none is running. */
static void spawnwatcher(void) {
	char lock[272];
	snprintf(lock, sizeof(lock), "%s.lock", cache);
	int fd = open(lock, O_RDWR | O_CREAT, 0600);
	if (fd < 0) return;
	if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
		close(fd);
		return;
	}

	if (fork() == 0) {
		setsid();
		int null = open("/dev/null", O_RDWR);
		dup2(null, STDIN_FILENO);
		dup2(null, STDOUT_FILENO);
		dup2(null, STDERR_FILENO);
		if (null > STDERR_FILENO) close(null);
		watch();
	}
	close(fd);
}

static void printlevel(char *side, int lvl) {
	if (lvl < 0) printf(" %s?", side);
	else printf(" %s%d", side, lvl);
}

int main(void) {
	char *rt = getenv("XDG_RUNTIME_DIR");
	snprintf(cache, sizeof(cache), "%s/kb-battery", rt ? rt : "/tmp");

	spawnwatcher();

	int left, right;
	FILE *f = fopen(cache, "r");
	if (!f) return 0;
	if (fscanf(f, "%d %d", &left, &right) == 2) {
		printf("󰌌");
		printlevel("L", left);
		printlevel("R", right);
		printf("\n");
	}
	fclose(f);
	return 0;
}
