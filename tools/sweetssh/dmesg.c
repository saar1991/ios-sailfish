/* dmesg for the WP210 iOS port: the kernel log buffer (proc_kmsgbuf, root only).
 *   dmesg        print it
 *   dmesg -w     print it, then keep printing new lines (Ctrl-C to stop) */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern int proc_kmsgbuf(void *buffer, uint32_t buffersize);
#define BUFSZ (1u << 20)

int
main(int argc, char **argv)
{
	int follow = argc > 1 && strcmp(argv[1], "-w") == 0;
	char *cur = malloc(BUFSZ), *prev = malloc(BUFSZ);
	if (cur == NULL || prev == NULL) {
		return 1;
	}
	int n = proc_kmsgbuf(cur, BUFSZ - 1);
	if (n <= 0) {
		perror("dmesg: proc_kmsgbuf (root only)");
		return 1;
	}
	cur[n] = 0;
	n = (int)strlen(cur);
	fwrite(cur, 1, (size_t)n, stdout);
	fflush(stdout);
	while (follow) {
		memcpy(prev, cur, (size_t)n + 1);
		int pn = n;
		sleep(1);
		n = proc_kmsgbuf(cur, BUFSZ - 1);
		if (n <= 0) {
			continue;
		}
		cur[n] = 0;
		n = (int)strlen(cur);
		/* the buffer is a window: find where the previous one's last 256 bytes are now */
		int tail = pn < 256 ? pn : 256;
		const char *key = prev + pn - tail;
		const char *at = NULL;
		for (const char *p = cur + n - tail; p >= cur; p--) {
			if (memcmp(p, key, (size_t)tail) == 0) {
				at = p + tail;
				break;
			}
		}
		if (at == NULL) {
			at = cur;       /* more than a whole buffer came in */
		}
		if (cur + n > at) {
			fwrite(at, 1, (size_t)(cur + n - at), stdout);
			fflush(stdout);
		}
	}
	return 0;
}
