/* SPDX-License-Identifier: MIT */
#include "qmi_codec.h"

#include <string.h>

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = v & 0xff;
	p[1] = v >> 8;
}

int qmi_build_request(uint8_t *buf, size_t max, uint16_t txn, uint16_t msg_id,
		      int tlv_type, const void *tlv_val, uint16_t tlv_len)
{
	size_t body = tlv_type >= 0 ? (size_t)3 + tlv_len : 0;

	if (max < QMI_HDR_LEN + body)
		return -1;
	buf[0] = QMI_FLAG_REQUEST;
	put16(buf + 1, txn);
	put16(buf + 3, msg_id);
	put16(buf + 5, (uint16_t)body);
	if (tlv_type >= 0) {
		buf[7] = (uint8_t)tlv_type;
		put16(buf + 8, tlv_len);
		if (tlv_len)
			memcpy(buf + 10, tlv_val, tlv_len);
	}
	return (int)(QMI_HDR_LEN + body);
}

int qmi_parse_hdr(const uint8_t *buf, size_t len, struct qmi_hdr *h)
{
	if (len < QMI_HDR_LEN)
		return -1;
	h->flags = buf[0];
	h->txn_id = qmi_le16(buf + 1);
	h->msg_id = qmi_le16(buf + 3);
	h->msg_len = qmi_le16(buf + 5);
	if ((size_t)h->msg_len > len - QMI_HDR_LEN)
		return -1;
	return 0;
}

const uint8_t *qmi_find_tlv(const uint8_t *payload, size_t plen, uint8_t type,
			    uint16_t *len_out)
{
	size_t off = 0;

	while (plen - off >= 3) {
		uint8_t t = payload[off];
		uint16_t l = qmi_le16(payload + off + 1);

		off += 3;
		if (l > plen - off)
			return NULL;
		if (t == type) {
			*len_out = l;
			return payload + off;
		}
		off += l;
	}
	return NULL;
}

int qmi_walk_tlvs(const uint8_t *payload, size_t plen,
		  void (*cb)(uint8_t, const uint8_t *, uint16_t, void *), void *ctx)
{
	size_t off = 0;

	while (off < plen) {
		uint16_t l;

		if (plen - off < 3)
			return -1;
		l = qmi_le16(payload + off + 1);
		if (l > plen - off - 3)
			return -1;
		cb(payload[off], payload + off + 3, l, ctx);
		off += 3 + (size_t)l;
	}
	return 0;
}

int qmi_check_result(const uint8_t *payload, size_t plen, uint16_t *qmi_err)
{
	uint16_t l;
	const uint8_t *v = qmi_find_tlv(payload, plen, QMI_TLV_RESULT, &l);

	*qmi_err = 0xffff;
	if (!v || l != 4)
		return -1;
	*qmi_err = qmi_le16(v + 2);
	return (qmi_le16(v) == 0 && *qmi_err == 0) ? 0 : -1;
}
