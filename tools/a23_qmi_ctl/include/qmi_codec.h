/* SPDX-License-Identifier: MIT */
#ifndef QMI_CODEC_H
#define QMI_CODEC_H

#include <stddef.h>
#include <stdint.h>

#define QMI_HDR_LEN 7
#define QMI_FLAG_REQUEST 0x00
#define QMI_FLAG_RESPONSE 0x02
#define QMI_FLAG_INDICATION 0x04
#define QMI_TLV_RESULT 0x02

struct qmi_hdr {
	uint8_t flags;
	uint16_t txn_id;
	uint16_t msg_id;
	uint16_t msg_len;
};

/* Builds header + optional single TLV. Returns total length or -1. */
int qmi_build_request(uint8_t *buf, size_t max, uint16_t txn, uint16_t msg_id,
		      int tlv_type, const void *tlv_val, uint16_t tlv_len);
/* Validates header against datagram length. Returns 0 or -1. */
int qmi_parse_hdr(const uint8_t *buf, size_t len, struct qmi_hdr *h);
/* Finds TLV in payload (strict bounds). Returns pointer to value or NULL. */
const uint8_t *qmi_find_tlv(const uint8_t *payload, size_t plen, uint8_t type,
			    uint16_t *len_out);
/* Walks TLVs: returns -1 on malformed, else 0. cb(type,val,len,ctx). */
int qmi_walk_tlvs(const uint8_t *payload, size_t plen,
		  void (*cb)(uint8_t, const uint8_t *, uint16_t, void *), void *ctx);
/* Checks TLV 0x02. Returns 0 if ok, else -1; *qmi_err gets error (0xffff = missing/bad). */
int qmi_check_result(const uint8_t *payload, size_t plen, uint16_t *qmi_err);

static inline uint16_t qmi_le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (p[1] << 8));
}
static inline uint32_t qmi_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

#endif
