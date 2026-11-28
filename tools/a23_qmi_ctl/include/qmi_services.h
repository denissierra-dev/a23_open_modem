/* SPDX-License-Identifier: MIT */
#ifndef QMI_SERVICES_H
#define QMI_SERVICES_H

#include <stdint.h>

#include "qrtr_client.h"

/* Service IDs */
#define QMI_SVC_WDS 1
#define QMI_SVC_DMS 2
#define QMI_SVC_NAS 3
#define QMI_SVC_WMS 5
#define QMI_SVC_VOICE 9
#define QMI_SVC_UIM 11
#define QMI_SVC_WDA 26

/* READ-ONLY message IDs. No SET_/START_/STOP_/RESET_ commands exist here. */
#define DMS_GET_REVISION 0x0023
#define DMS_GET_IDS 0x0025
#define DMS_GET_OPERATING_MODE 0x002D
#define UIM_GET_CARD_STATUS 0x002F
#define NAS_GET_SERVING_SYSTEM 0x0024 /* used only for MCC/MNC + RAT */
#define NAS_GET_SYS_INFO 0x004D
#define NAS_GET_SIGNAL_INFO 0x004F
#define WDA_GET_DATA_FORMAT 0x0021
#define WDS_GET_PROFILE_LIST 0x002A

#define QS_MAX_SERVICES 128
#define QS_TIMEOUT_MS 2000

struct qs_ctx {
	int fd;
	uint32_t local_node;
	uint32_t node; /* target node (0 = modem MPSS) */
	int show_ids;
	int nsvc;
	struct qrtr_service svc[QS_MAX_SERVICES];
	uint16_t txn;
};

int qs_init(struct qs_ctx *c, uint32_t node, int show_ids);
void qs_close(struct qs_ctx *c);

/* Each returns 0 on success, -1 on failure. */
int qs_cmd_lookup(struct qs_ctx *c);
int qs_cmd_dms(struct qs_ctx *c);
int qs_cmd_uim(struct qs_ctx *c);
int qs_cmd_nas(struct qs_ctx *c);
int qs_cmd_wda(struct qs_ctx *c);
int qs_cmd_wds(struct qs_ctx *c);
int qs_cmd_all(struct qs_ctx *c);

#endif
