/*
 * sweetat: talk to the WP210 modem's AT port on iOS (xnu 0344 /dev/sweetat = Android's ttyC0, CCCI_UART2).
 *
 *   sweetat 'AT+CGMR'            send one command, print the answer up to OK / ERROR (10 s at most)
 *   sweetat -t 60 'AT+COPS=?'    the same with another time limit (seconds)
 *   sweetat -m [SECONDS]         only listen (unsolicited messages), 10 s by default
 *
 * Whatever the modem sent since the last reader (it is kept in the kernel) is printed first, marked "<<".
 * Needs the modem running (md 6) and ready (HS2).
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

static double
now(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (double)tv.tv_sec + tv.tv_usec / 1e6;
}

/* print complete lines; returns 1 when a final result code went past */
static int
feed(char *line, size_t *len, const char *data, size_t n, int show_old)
{
	int final = 0;
	for (size_t i = 0; i < n; i++) {
		char c = data[i];
		if (c == '\r' || c == '\n') {
			if (*len) {
				line[*len] = 0;
				printf("%s%s\n", show_old ? "<< " : "", line);
				if (!show_old && (!strcmp(line, "OK") || !strcmp(line, "ERROR") || !strncmp(line, "+CME ERROR", 10) ||
				    !strncmp(line, "+CMS ERROR", 10) || !strcmp(line, "NO CARRIER"))) {
					final = 1;
				}
				*len = 0;
			}
		} else if (*len < 4000) {
			line[(*len)++] = c;
		}
	}
	fflush(stdout);
	return final;
}

int
main(int argc, char **argv)
{
	double limit = 10;
	int listen_only = 0, ai = 1;
	const char *cmd = NULL;
	while (ai < argc && argv[ai][0] == '-') {
		if (!strcmp(argv[ai], "-t") && ai + 1 < argc) {
			limit = atof(argv[ai + 1]);
			ai += 2;
		} else if (!strcmp(argv[ai], "-m")) {
			listen_only = 1;
			ai++;
			if (ai < argc && argv[ai][0] != '-') {
				limit = atof(argv[ai++]);
			}
		} else {
			break;
		}
	}
	if (!listen_only) {
		if (ai >= argc) {
			fprintf(stderr, "usage: sweetat [-t SECONDS] 'AT...' | sweetat -m [SECONDS]\n");
			return 2;
		}
		cmd = argv[ai];
	}
	int fd = open("/dev/sweetat", O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "sweetat: /dev/sweetat: %s\n", strerror(errno));
		return 1;
	}
	char buf[1024], line[4096];
	size_t len = 0;
	if (cmd) {
		/* print what was waiting before our command (the kernel answers at once when something is there,
		 * else after 1 s with EAGAIN) */
		ssize_t n = read(fd, buf, sizeof(buf));
		while (n > 0) {
			feed(line, &len, buf, (size_t)n, 1);
			if (n < (ssize_t)sizeof(buf)) {
				break;
			}
			n = read(fd, buf, sizeof(buf));
		}
		if (len) {
			line[len] = 0;
			printf("<< %s\n", line);
			len = 0;
		}
		char out[4100];
		int k = snprintf(out, sizeof(out), "%s\r", cmd);
		if (write(fd, out, (size_t)k) != k) {
			fprintf(stderr, "sweetat: write: %s\n", strerror(errno));
			close(fd);
			return 1;
		}
		printf(">> %s\n", cmd);
		fflush(stdout);
	}
	double end = now() + limit;
	int done = 0;
	while (!done && now() < end) {
		ssize_t n = read(fd, buf, sizeof(buf));
		if (n < 0) {
			if (errno == EAGAIN || errno == EINTR) {
				continue;
			}
			fprintf(stderr, "sweetat: read: %s\n", strerror(errno));
			break;
		}
		if (n > 0 && feed(line, &len, buf, (size_t)n, 0) && cmd) {
			done = 1;
		}
	}
	if (len) {
		line[len] = 0;
		printf("%s\n", line);
	}
	if (cmd && !done) {
		printf("(no final result in %.0f s)\n", limit);
	}
	close(fd);
	return done || !cmd ? 0 : 1;
}
