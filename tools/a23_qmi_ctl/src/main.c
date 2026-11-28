/* SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "qmi_services.h"

static void usage(const char *a0)
{
	fprintf(stderr,
		"a23_qmi_ctl - read-only QMI validator over AF_QIPCRTR\n"
		"usage: %s [--node N] [--show-ids] <lookup|dms|uim|nas|wda|wds|all>\n",
		a0);
}

int main(int argc, char **argv)
{
	struct qs_ctx c;
	uint32_t node = 0;
	int show = 0, i, rc;
	const char *cmd = NULL;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--show-ids"))
			show = 1;
		else if (!strcmp(argv[i], "--node") && i + 1 < argc)
			node = (uint32_t)strtoul(argv[++i], NULL, 0);
		else if (argv[i][0] != '-' && !cmd)
			cmd = argv[i];
		else {
			usage(argv[0]);
			return 2;
		}
	}
	if (!cmd) {
		usage(argv[0]);
		return 2;
	}
	if (qs_init(&c, node, show) < 0)
		return 1;
	if (!strcmp(cmd, "lookup"))
		rc = qs_cmd_lookup(&c);
	else if (!strcmp(cmd, "dms"))
		rc = qs_cmd_dms(&c);
	else if (!strcmp(cmd, "uim"))
		rc = qs_cmd_uim(&c);
	else if (!strcmp(cmd, "nas"))
		rc = qs_cmd_nas(&c);
	else if (!strcmp(cmd, "wda"))
		rc = qs_cmd_wda(&c);
	else if (!strcmp(cmd, "wds"))
		rc = qs_cmd_wds(&c);
	else if (!strcmp(cmd, "all"))
		rc = qs_cmd_all(&c);
	else {
		usage(argv[0]);
		rc = 2;
	}
	qs_close(&c);
	return rc ? 1 : 0;
}
