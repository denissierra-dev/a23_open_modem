/* SPDX-License-Identifier: MIT */
#include "qrtr_client.h"

#include <errno.h>
#include <poll.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int qrtr_open(uint32_t *local_node)
{
	struct a23_sockaddr_qrtr sq;
	socklen_t sl = sizeof(sq);
	int fd = socket(AF_QIPCRTR, SOCK_DGRAM, 0);

	if (fd < 0)
		return -1;
	memset(&sq, 0, sizeof(sq));
	if (getsockname(fd, (struct sockaddr *)&sq, &sl) < 0)
		goto err;
	sq.sq_family = AF_QIPCRTR;
	sq.sq_port = 0; /* autoselect */
	if (bind(fd, (struct sockaddr *)&sq, sizeof(sq)) < 0)
		goto err;
	sl = sizeof(sq);
	if (getsockname(fd, (struct sockaddr *)&sq, &sl) < 0)
		goto err;
	*local_node = sq.sq_node;
	return fd;
err:
	{
		int e = errno;
		close(fd);
		errno = e;
	}
	return -1;
}

int qrtr_send(int fd, uint32_t node, uint32_t port, const void *buf, size_t len)
{
	struct a23_sockaddr_qrtr sq;

	memset(&sq, 0, sizeof(sq));
	sq.sq_family = AF_QIPCRTR;
	sq.sq_node = node;
	sq.sq_port = port;
	return (int)sendto(fd, buf, len, 0, (struct sockaddr *)&sq, sizeof(sq));
}

/* Waits for a datagram; stores source address. 0=timeout, -1=error. */
static int recv_any(int fd, struct a23_sockaddr_qrtr *src, void *buf,
		    size_t max, int timeout_ms)
{
	struct pollfd p = { .fd = fd, .events = POLLIN };
	int r;
	socklen_t sl = sizeof(*src);

	do {
		r = poll(&p, 1, timeout_ms);
	} while (r < 0 && errno == EINTR);
	if (r <= 0)
		return r;
	r = (int)recvfrom(fd, buf, max, 0, (struct sockaddr *)src, &sl);
	return r < 0 ? -1 : (r == 0 ? -2 : r);
}

int qrtr_recv_from(int fd, uint32_t node, uint32_t port, void *buf, size_t max,
		   int timeout_ms)
{
	long long end = now_ms() + timeout_ms;

	for (;;) {
		struct a23_sockaddr_qrtr src;
		long long left = end - now_ms();
		int r;

		if (left < 0)
			left = 0;
		r = recv_any(fd, &src, buf, max, (int)left);
		if (r == -2)
			continue;
		if (r <= 0)
			return r;
		if (src.sq_node == node && src.sq_port == port)
			return r;
		if (left == 0)
			return 0;
	}
}

int qrtr_lookup(int fd, uint32_t local_node, uint32_t want_node,
		struct qrtr_service *out, size_t max, int timeout_ms)
{
	struct qrtr_ctrl_pkt pkt;
	size_t n = 0;
	long long end = now_ms() + timeout_ms;

	memset(&pkt, 0, sizeof(pkt));
	pkt.cmd = QRTR_TYPE_NEW_LOOKUP; /* host == LE on all targets we care about */
	if (qrtr_send(fd, local_node, QRTR_PORT_CTRL, &pkt, sizeof(pkt)) < 0)
		return -1;

	for (;;) {
		struct a23_sockaddr_qrtr src;
		struct qrtr_ctrl_pkt rp;
		long long left = end - now_ms();
		int r;

		if (left <= 0)
			break;
		r = recv_any(fd, &src, &rp, sizeof(rp), (int)left);
		if (r == -1)
			return -1;
		if (r == 0)
			break;
		if (r < (int)sizeof(rp) || src.sq_port != QRTR_PORT_CTRL ||
		    rp.cmd != QRTR_TYPE_NEW_SERVER)
			continue;
		if (!rp.server.service && !rp.server.instance &&
		    !rp.server.node && !rp.server.port)
			break; /* end-of-list marker */
		if (rp.server.node != want_node || n >= max)
			continue;
		out[n].service = rp.server.service;
		out[n].version = rp.server.instance & 0xff;
		out[n].instance = rp.server.instance >> 8;
		out[n].node = rp.server.node;
		out[n].port = rp.server.port;
		n++;
	}
	return (int)n;
}
