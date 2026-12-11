/*
 * sweetgl-pan-test: Mesa panfrost (GLES) on the Mali-G610 through the SweetMali service, without EAGL:
 * sweetgl_selftest()'s offscreen triangle, read back and checked, with the log on stderr.
 *
 *   sweetgl-pan-test [PAN_MESA_DEBUG flags, e.g. "sync,trace"]
 */
#include <stdio.h>
#include <stdlib.h>

#include "sweetgl.h"

int
main(int argc, char **argv)
{
	setenv("SWEETGL_STDERR", "1", 1);
	if (argc > 1) {
		setenv("PAN_MESA_DEBUG", argv[1], 1);
	}
	if (!sweetgl_init()) {
		fprintf(stderr, "sweetgl-pan-test: no GPU screen (SweetMali service, firmware?)\n");
		return 1;
	}
	int ok = sweetgl_selftest();
	printf("%s\n", ok ? "SELFTEST OK" : "SELFTEST FAILED");
	return ok ? 0 : 2;
}
