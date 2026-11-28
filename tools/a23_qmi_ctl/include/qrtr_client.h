/* SPDX-License-Identifier: MIT */
#ifndef QRTR_CLIENT_H
#define QRTR_CLIENT_H

#include <stddef.h>
#include <stdint.h>
#include <sys/socket.h>

/* Defined locally: do not depend on host kernel headers. */
#ifndef AF_QIPCRTR
#define AF_QIPCRTR 42
#endif
#define QRTR_PORT_CTRL 0xfffffffeU

enum qrtr_pkt_type {
	QRTR_TYPE_NEW_SERVER = 4,
	QRTR_TYPE_NEW_LOOKUP = 10,
};

struct a23_sockaddr_qrtr {
	sa_family_t sq_family;
	uint32_t sq_node;
	uint32_t sq_port;
};

struct qrtr_ctrl_pkt {
	uint32_t cmd;
	union {
		struct {
			uint32_t service;
			uint32_t instance; /* version | (instance << 8) */
			uint32_t node;
			uint32_t port;
		} server;
		struct {
			uint32_t node;
			uint32_t port;
		} client;
	};
} __attribute__((packed));

struct qrtr_service {
	uint32_t service, version, instance, node, port;
};

/* Opens AF_QIPCRTR datagram socket and binds it. Returns fd or -1 (errno). */
int qrtr_open(uint32_t *local_node);
/* Lookup of all services via ctrl port; keeps only entries with node==want_node.
 * Returns count (>=0) or -1 on error. Never blocks beyond timeout_ms per reply. */
int qrtr_lookup(int fd, uint32_t local_node, uint32_t want_node,
		struct qrtr_service *out, size_t max, int timeout_ms);
int qrtr_send(int fd, uint32_t node, uint32_t port, const void *buf, size_t len);
/* Receive datagram from (node,port) only. Returns len, 0 on timeout, -1 on error. */
int qrtr_recv_from(int fd, uint32_t node, uint32_t port, void *buf, size_t max,
		   int timeout_ms);

#endif
