/* SPDX-License-Identifier: MIT */
#include "qmi_services.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "qmi_codec.h"

#define RESP_MAX 4096

static const struct {
	uint32_t id;
	const char *name;
	int required;
} svc_names[] = {
	{ 1, "WDS", 1 }, { 2, "DMS", 1 }, { 3, "NAS", 1 }, { 4, "QOS", 0 },
	{ 5, "WMS", 1 }, { 7, "AUTH", 0 }, { 8, "AT", 0 }, { 9, "VOICE", 1 },
	{ 10, "CAT", 0 }, { 11, "UIM", 1 }, { 12, "PBM", 0 }, { 15, "TEST", 0 },
	{ 16, "LOC", 0 }, { 17, "SAR", 0 }, { 22, "TIME", 0 }, { 23, "TS", 0 },
	{ 24, "TMD", 0 }, { 26, "WDA", 1 }, { 29, "CSVT", 0 }, { 34, "COEX", 0 },
	{ 36, "PDC", 0 }, { 41, "RFRPE", 0 }, { 42, "DSD", 0 }, { 43, "SSCTL", 0 },
	{ 49, "IPA", 0 }, { 51, "CORESIGHT", 0 }, { 66, "SERVREG_NOTIF", 0 },
};

static const char *svc_name(uint32_t id)
{
	size_t i;

	for (i = 0; i < sizeof(svc_names) / sizeof(svc_names[0]); i++)
		if (svc_names[i].id == id)
			return svc_names[i].name;
	return "<unknown>";
}

/* ---- bounded reader ---- */
struct rd {
	const uint8_t *p;
	size_t len, off;
	int err;
};

static uint32_t rd_n(struct rd *r, unsigned int n)
{
	uint32_t v = 0;
	unsigned int i;

	if (r->err || r->len - r->off < n) {
		r->err = 1;
		return 0;
	}
	for (i = 0; i < n; i++)
		v |= (uint32_t)r->p[r->off + i] << (8 * i);
	r->off += n;
	return v;
}
static uint8_t rd8(struct rd *r) { return (uint8_t)rd_n(r, 1); }
static uint16_t rd16(struct rd *r) { return (uint16_t)rd_n(r, 2); }

static struct rd rd_init(const uint8_t *p, size_t len)
{
	struct rd r = { p, len, 0, 0 };

	return r;
}

/* ---- context / call ---- */
int qs_init(struct qs_ctx *c, uint32_t node, int show_ids)
{
	memset(c, 0, sizeof(*c));
	c->node = node;
	c->show_ids = show_ids;
	c->txn = 1;
	c->fd = qrtr_open(&c->local_node);
	if (c->fd < 0) {
		fprintf(stderr, "error: AF_QIPCRTR socket/bind: %s\n", strerror(errno));
		return -1;
	}
	c->nsvc = qrtr_lookup(c->fd, c->local_node, node, c->svc, QS_MAX_SERVICES, QS_TIMEOUT_MS);
	if (c->nsvc < 0) {
		fprintf(stderr, "error: QRTR lookup: %s\n", strerror(errno));
		close(c->fd);
		c->fd = -1;
		return -1;
	}
	return 0;
}

void qs_close(struct qs_ctx *c)
{
	if (c->fd >= 0)
		close(c->fd);
	c->fd = -1;
}

static const struct qrtr_service *find_svc(const struct qs_ctx *c, uint32_t id)
{
	int i;

	for (i = 0; i < c->nsvc; i++)
		if (c->svc[i].service == id)
			return &c->svc[i];
	return NULL;
}

/* Sends request, waits for matching response. On success returns 0 and sets
 * payload and plen into buf. Prints diagnostics on failure. */
static int qmi_call(struct qs_ctx *c, uint32_t svc, uint16_t msg_id, int tlv_type,
		    const void *tlv, uint16_t tlv_len, uint8_t *buf,
		    const uint8_t **payload, size_t *plen)
{
	const struct qrtr_service *s = find_svc(c, svc);
	uint8_t req[64];
	uint16_t txn = c->txn++;
	int n, tries = 0;

	if (!c->txn)
		c->txn = 1;
	if (!s) {
		fprintf(stderr, "  [%s] service not found on node %u\n", svc_name(svc), c->node);
		return -1;
	}
	n = qmi_build_request(req, sizeof(req), txn, msg_id, tlv_type, tlv, tlv_len);
	if (n < 0 || qrtr_send(c->fd, s->node, s->port, req, (size_t)n) < 0) {
		fprintf(stderr, "  [%s] 0x%04x send failed: %s\n", svc_name(svc), msg_id, strerror(errno));
		return -1;
	}
	while (tries++ < 32) { /* skip indications / stale responses */
		struct qmi_hdr h;
		uint16_t qerr;
		int r = qrtr_recv_from(c->fd, s->node, s->port, buf, RESP_MAX, QS_TIMEOUT_MS);

		if (r == 0) {
			fprintf(stderr, "  [%s] 0x%04x timeout\n", svc_name(svc), msg_id);
			return -1;
		}
		if (r < 0) {
			fprintf(stderr, "  [%s] recv failed: %s\n", svc_name(svc), strerror(errno));
			return -1;
		}
		if (qmi_parse_hdr(buf, (size_t)r, &h) < 0) {
			fprintf(stderr, "  [%s] malformed QMI header\n", svc_name(svc));
			return -1;
		}
		if (h.flags == QMI_FLAG_INDICATION || h.flags != QMI_FLAG_RESPONSE ||
		    h.txn_id != txn || h.msg_id != msg_id)
			continue;
		*payload = buf + QMI_HDR_LEN;
		*plen = h.msg_len;
		if (qmi_check_result(*payload, *plen, &qerr) < 0) {
			fprintf(stderr, "  [%s] 0x%04x failed: QMI error 0x%04x\n", svc_name(svc), msg_id, qerr);
			return -1;
		}
		return 0;
	}
	fprintf(stderr, "  [%s] 0x%04x: no matching response\n", svc_name(svc), msg_id);
	return -1;
}

static void print_mask(const char *label, const uint8_t *v, uint16_t len, int show)
{
	char s[64];
	size_t n = len < sizeof(s) - 1 ? len : sizeof(s) - 1, i;

	memcpy(s, v, n);
	s[n] = 0;
	if (!show && n > 4)
		for (i = 0; i + 4 < n; i++)
			s[i] = '*';
	printf("  %-10s %s\n", label, s);
}

/* ---- lookup ---- */
int qs_cmd_lookup(struct qs_ctx *c)
{
	size_t i;
	int i2, missing = 0;

	printf("== QRTR lookup (node %u, local node %u): %d services ==\n", c->node, c->local_node, c->nsvc);
	printf("  %-5s %-14s %-4s %-5s %-5s %s\n", "SVC", "NAME", "VER", "INST", "NODE", "PORT");
	for (i2 = 0; i2 < c->nsvc; i2++) {
		const struct qrtr_service *s = &c->svc[i2];

		printf("  %-5u %-14s %-4u %-5u %-5u %u\n", s->service, svc_name(s->service),
		       s->version, s->instance, s->node, s->port);
	}
	printf("-- required by ModemManager/libqmi --\n");
	for (i = 0; i < sizeof(svc_names) / sizeof(svc_names[0]); i++) {
		const struct qrtr_service *s;

		if (!svc_names[i].required)
			continue;
		s = find_svc(c, svc_names[i].id);
		if (s)
			printf("  [OK]      %-6s (%u) port %u\n", svc_names[i].name, svc_names[i].id, s->port);
		else {
			printf("  [MISSING] %-6s (%u)\n", svc_names[i].name, svc_names[i].id);
			missing++;
		}
	}
	return missing ? -1 : 0;
}

/* ---- DMS ---- */
static const char *opmode_str(uint8_t m)
{
	static const char *n[] = { "online", "low-power", "factory-test", "offline",
				   "resetting", "shutting-down", "persistent-low-power",
				   "mode-only-low-power" };
	return m < 8 ? n[m] : "unknown";
}

int qs_cmd_dms(struct qs_ctx *c)
{
	uint8_t buf[RESP_MAX];
	const uint8_t *p, *v;
	size_t pl;
	uint16_t l;
	int rc = 0;

	printf("== DMS ==\n");
	if (qmi_call(c, QMI_SVC_DMS, DMS_GET_REVISION, -1, NULL, 0, buf, &p, &pl) == 0) {
		v = qmi_find_tlv(p, pl, 0x01, &l);
		if (v)
			printf("  Revision   %.*s\n", (int)l, (const char *)v);
	} else
		rc = -1;
	if (qmi_call(c, QMI_SVC_DMS, DMS_GET_IDS, -1, NULL, 0, buf, &p, &pl) == 0) {
		static const struct { uint8_t t; const char *n; } ids[] = {
			{ 0x10, "ESN" }, { 0x11, "IMEI" }, { 0x12, "MEID" }, { 0x13, "IMEI-SV" } };
		size_t i;

		for (i = 0; i < 4; i++) {
			v = qmi_find_tlv(p, pl, ids[i].t, &l);
			if (v && l)
				print_mask(ids[i].n, v, l, c->show_ids);
		}
		if (!c->show_ids)
			printf("  (identifiers masked; use --show-ids)\n");
	} else
		rc = -1;
	if (qmi_call(c, QMI_SVC_DMS, DMS_GET_OPERATING_MODE, -1, NULL, 0, buf, &p, &pl) == 0) {
		v = qmi_find_tlv(p, pl, 0x01, &l);
		if (v && l >= 1)
			printf("  OpMode     %u (%s)\n", v[0], opmode_str(v[0]));
	} else
		rc = -1;
	return rc;
}

/* ---- UIM ---- */
static const char *card_state(uint8_t s)
{
	return s == 0 ? "absent" : s == 1 ? "present" : s == 2 ? "error" : "unknown";
}
static const char *app_type(uint8_t t)
{
	static const char *n[] = { "unknown", "SIM", "USIM", "RUIM", "CSIM", "ISIM" };
	return t < 6 ? n[t] : "other";
}
static const char *app_state(uint8_t s)
{
	static const char *n[] = { "unknown", "detected", "pin1-required", "puk1-required",
				   "personalization", "pin1-blocked", "illegal", "ready" };
	return s < 8 ? n[s] : "other";
}

int qs_cmd_uim(struct qs_ctx *c)
{
	uint8_t buf[RESP_MAX];
	const uint8_t *p, *v;
	size_t pl;
	uint16_t l;
	struct rd r;
	unsigned int nslots, s;

	printf("== UIM ==\n");
	if (qmi_call(c, QMI_SVC_UIM, UIM_GET_CARD_STATUS, -1, NULL, 0, buf, &p, &pl) < 0)
		return -1;
	v = qmi_find_tlv(p, pl, 0x10, &l);
	if (!v) {
		fprintf(stderr, "  card status TLV 0x10 missing\n");
		return -1;
	}
	r = rd_init(v, l);
	{
		unsigned int gw = rd16(&r), x1 = rd16(&r);

		printf("  primary GW idx %u, 1X idx %u (0xffff = none)\n", gw, x1);
	}
	rd16(&r);
	rd16(&r);
	nslots = rd8(&r);
	for (s = 0; s < nslots && !r.err; s++) {
		uint8_t cs = rd8(&r);
		unsigned int napps, a;

		rd8(&r); rd8(&r); rd8(&r); /* upin state, upin retries, upuk retries */
		rd8(&r);                   /* error code */
		napps = rd8(&r);
		printf("  slot %u: card %s, %u app(s)\n", s + 1, card_state(cs), napps);
		for (a = 0; a < napps && !r.err; a++) {
			uint8_t type = rd8(&r), state = rd8(&r), aidl;
			unsigned int i;

			rd8(&r); rd8(&r); rd8(&r); rd8(&r); /* personalization */
			aidl = rd8(&r);
			printf("    app %u: %-5s %-14s AID=", a + 1, app_type(type), app_state(state));
			for (i = 0; i < aidl && !r.err; i++)
				printf("%02X", rd8(&r));
			printf("\n");
			rd8(&r);                   /* univ pin */
			rd8(&r); rd8(&r); rd8(&r); /* pin1 state/retries, puk1 retries */
			rd8(&r); rd8(&r); rd8(&r); /* pin2 state/retries, puk2 retries */
		}
	}
	if (r.err) {
		fprintf(stderr, "  card status truncated/malformed\n");
		return -1;
	}
	return 0;
}

/* ---- NAS ---- */
static const char *srv_status(uint8_t s)
{
	static const char *n[] = { "no-service", "limited", "service", "limited-regional", "power-save" };
	return s < 5 ? n[s] : "unknown";
}
static const char *radio_if(int8_t r)
{
	switch (r) {
	case 0: return "none";
	case 1: return "CDMA1x";
	case 2: return "EVDO";
	case 4: return "GSM";
	case 5: return "UMTS";
	case 8: return "LTE";
	case 12: return "NR5G";
	default: return "other";
	}
}

int qs_cmd_nas(struct qs_ctx *c)
{
	uint8_t buf[RESP_MAX];
	const uint8_t *p, *v;
	size_t pl;
	uint16_t l;
	int rc = 0;
	static const struct { uint8_t t; const char *n; } rats[] = {
		{ 0x12, "GSM" }, { 0x13, "WCDMA" }, { 0x14, "LTE" } };
	size_t i;

	printf("== NAS ==\n");
	if (qmi_call(c, QMI_SVC_NAS, NAS_GET_SYS_INFO, -1, NULL, 0, buf, &p, &pl) == 0) {
		for (i = 0; i < 3; i++) {
			v = qmi_find_tlv(p, pl, rats[i].t, &l);
			if (v && l >= 1)
				printf("  %-6s service: %s\n", rats[i].n, srv_status(v[0]));
		}
	} else
		rc = -1;
	/* MCC/MNC and registered RAT come from Get Serving System (read-only). */
	if (qmi_call(c, QMI_SVC_NAS, NAS_GET_SERVING_SYSTEM, -1, NULL, 0, buf, &p, &pl) == 0) {
		v = qmi_find_tlv(p, pl, 0x01, &l);
		if (v) {
			struct rd r = rd_init(v, l);
			uint8_t reg = rd8(&r), cs = rd8(&r), ps = rd8(&r), sel = rd8(&r), n = rd8(&r);

			(void)sel;
			if (!r.err) {
				static const char *rs[] = { "not-registered", "registered", "searching", "denied", "unknown" };
				unsigned int k;

				printf("  Registration: %s (CS attach %u, PS attach %u)\n", reg < 5 ? rs[reg] : "?", cs, ps);
				printf("  Radio IF:    ");
				for (k = 0; k < n && !r.err; k++)
					printf(" %s", radio_if((int8_t)rd8(&r)));
				printf("\n");
			}
		}
		v = qmi_find_tlv(p, pl, 0x12, &l);
		if (v && l >= 4) {
			unsigned int mcc = qmi_le16(v), mnc = qmi_le16(v + 2);

			printf("  PLMN:        MCC=%03u MNC=%02u\n", mcc, mnc);
		}
	} else
		rc = -1;
	if (qmi_call(c, QMI_SVC_NAS, NAS_GET_SIGNAL_INFO, -1, NULL, 0, buf, &p, &pl) == 0) {
		v = qmi_find_tlv(p, pl, 0x12, &l);
		if (v && l >= 1)
			printf("  GSM   RSSI %d dBm\n", (int8_t)v[0]);
		v = qmi_find_tlv(p, pl, 0x13, &l);
		if (v && l >= 3)
			printf("  WCDMA RSSI %d dBm, ECIO %.1f dB\n", (int8_t)v[0], (int16_t)qmi_le16(v + 1) / -2.0);
		v = qmi_find_tlv(p, pl, 0x14, &l);
		if (v && l >= 6)
			printf("  LTE   RSSI %d dBm, RSRQ %d dB, RSRP %d dBm, SNR %.1f dB\n",
			       (int8_t)v[0], (int8_t)v[1], (int16_t)qmi_le16(v + 2),
			       (int16_t)qmi_le16(v + 4) / 10.0);
	} else
		rc = -1;
	return rc;
}

/* ---- WDA ---- */
int qs_cmd_wda(struct qs_ctx *c)
{
	uint8_t buf[RESP_MAX];
	const uint8_t *p, *v;
	size_t pl;
	uint16_t l;
	static const char *agg[] = { "disabled", "TLP", "QC-NCM", "MBIM", "RNDIS", "QMAP", "QMAPv5" };
	static const struct { uint8_t t; const char *n; } a[] = { { 0x12, "UL aggregation" }, { 0x13, "DL aggregation" } };
	size_t i;

	uint8_t ep_id[8] = { 5, 0, 0, 0, 1, 0, 0, 0 }; /* EP_TYPE_EMBEDDED (5), iface_id=1 */

	printf("== WDA ==\n");
	if (qmi_call(c, QMI_SVC_WDA, WDA_GET_DATA_FORMAT, 0x10, ep_id, sizeof(ep_id), buf, &p, &pl) < 0)
		return -1;
	v = qmi_find_tlv(p, pl, 0x10, &l);
	if (v && l >= 1)
		printf("  QoS format:      %u\n", v[0]);
	v = qmi_find_tlv(p, pl, 0x11, &l);
	if (v && l >= 4) {
		uint32_t x = qmi_le32(v);

		printf("  Link layer:      %u (%s)\n", x, x == 1 ? "802.3" : x == 2 ? "raw-IP" : "?");
	}
	for (i = 0; i < 2; i++) {
		v = qmi_find_tlv(p, pl, a[i].t, &l);
		if (v && l >= 4) {
			uint32_t x = qmi_le32(v);

			printf("  %-16s %u (%s)\n", a[i].n, x, x < 7 ? agg[x] : "?");
		}
	}
	v = qmi_find_tlv(p, pl, 0x15, &l);
	if (v && l >= 4)
		printf("  DL max datagrams: %u\n", qmi_le32(v));
	v = qmi_find_tlv(p, pl, 0x16, &l);
	if (v && l >= 4)
		printf("  DL max size:     %u\n", qmi_le32(v));
	return 0;
}

/* ---- WDS ---- */
int qs_cmd_wds(struct qs_ctx *c)
{
	uint8_t buf[RESP_MAX];
	const uint8_t *p, *v;
	uint8_t type3gpp = 0;
	size_t pl;
	uint16_t l;
	struct rd r;
	unsigned int n, i;

	printf("== WDS ==\n");
	if (qmi_call(c, QMI_SVC_WDS, WDS_GET_PROFILE_LIST, 0x10, &type3gpp, 1, buf, &p, &pl) < 0)
		return -1;
	v = qmi_find_tlv(p, pl, 0x01, &l);
	if (!v) {
		printf("  no profile list TLV\n");
		return 0;
	}
	r = rd_init(v, l);
	n = rd8(&r);
	printf("  %u 3GPP profile(s)\n", n);
	for (i = 0; i < n && !r.err; i++) {
		uint8_t t = rd8(&r), idx = rd8(&r), nl = rd8(&r);

		if (r.err || r.len - r.off < nl) {
			r.err = 1;
			break;
		}
		printf("    #%u type %u name \"%.*s\"\n", idx, t, (int)nl, (const char *)(r.p + r.off));
		r.off += nl;
	}
	if (r.err) {
		fprintf(stderr, "  profile list truncated/malformed\n");
		return -1;
	}
	return 0;
}

/* ---- all ---- */
int qs_cmd_all(struct qs_ctx *c)
{
	int req_missing = qs_cmd_lookup(c) < 0;
	int fails = 0;

	fails += qs_cmd_dms(c) < 0;
	fails += qs_cmd_uim(c) < 0;
	fails += qs_cmd_nas(c) < 0;
	fails += qs_cmd_wda(c) < 0;
	fails += qs_cmd_wds(c) < 0;
	printf("\n== VERDICT qrtr://%u for ModemManager ==\n", c->node);
	printf("  required services: %s\n", req_missing ? "INCOMPLETE" : "all present");
	printf("  query failures:    %d/5\n", fails);
	if (!req_missing && !fails)
		printf("  => COMPATIBLE\n");
	else if (!req_missing)
		printf("  => PARTIAL (services present, some queries failed)\n");
	else
		printf("  => NOT COMPATIBLE\n");
	return (req_missing || fails) ? -1 : 0;
}
