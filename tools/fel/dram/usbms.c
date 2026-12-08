/* usbms.c: see usbms.h. Register offsets as in carplay.c and musb.c (the Allwinner
   layout, from Linux drivers/usb/musb/sunxi.c); host-mode bits from the Mentor core
   (Linux musb_regs.h). The type/interval registers sit 2 bytes higher than in the
   plain Mentor map ("sunxi has a 2 byte hole before the txtype register"). */
#include "lib.h"
#include "usbms.h"

#define USB0       0x04100000u
#define FIFO(n)    (USB0 + (n) * 4)
#define POWER      (USB0 + 0x40)
#define DEVCTL     (USB0 + 0x41)
#define INDEX      (USB0 + 0x42)
#define VEND0      (USB0 + 0x43)
#define INTRUSB    (USB0 + 0x4C)
#define INTRUSBE   (USB0 + 0x50)
#define TXMAXP     (USB0 + 0x80)
#define CSR0       (USB0 + 0x82)
#define TXCSR      (USB0 + 0x82)
#define RXMAXP     (USB0 + 0x84)
#define RXCSR      (USB0 + 0x86)
#define COUNT0     (USB0 + 0x88)
#define RXCOUNT    (USB0 + 0x88)
#define TXTYPE     (USB0 + 0x8C)          /* TYPE0 for endpoint 0 */
#define TXINTERVAL (USB0 + 0x8D)          /* NAKLIMIT0 for endpoint 0 */
#define RXTYPE     (USB0 + 0x8E)
#define RXINTERVAL (USB0 + 0x8F)
#define TXFIFOSZ   (USB0 + 0x90)
#define TXFIFOADD  (USB0 + 0x92)
#define RXFIFOSZ   (USB0 + 0x94)
#define RXFIFOADD  (USB0 + 0x96)
#define TXFUNCADDR (USB0 + 0x98)
#define TXHUBADDR  (USB0 + 0x9A)
#define TXHUBPORT  (USB0 + 0x9B)
#define RXFUNCADDR (USB0 + 0x9C)
#define RXHUBADDR  (USB0 + 0x9E)
#define RXHUBPORT  (USB0 + 0x9F)
#define ISCR       (USB0 + 0x400)

/* CSR0, host */
#define H0_RXPKTRDY  0x01
#define H0_TXPKTRDY  0x02
#define H0_RXSTALL   0x04
#define H0_SETUPPKT  0x08
#define H0_ERROR     0x10
#define H0_REQPKT    0x20
#define H0_STATUSPKT 0x40
#define H0_NAKTIMEOUT 0x80
/* TXCSR, host */
#define HT_TXPKTRDY  0x0001
#define HT_FIFONE    0x0002
#define HT_ERROR     0x0004
#define HT_FLUSH     0x0008
#define HT_RXSTALL   0x0020
#define HT_CLRTOG    0x0040
#define HT_NAKTIMEOUT 0x0080
#define HT_MODE      0x2000
/* RXCSR, host */
#define HR_RXPKTRDY  0x0001
#define HR_ERROR     0x0004
#define HR_NAKTIMEOUT 0x0008
#define HR_FLUSH     0x0010
#define HR_REQPKT    0x0020
#define HR_RXSTALL   0x0040
#define HR_CLRTOG    0x0080

#define ADDR 1
#define EP   1                             /* our host endpoint (FIFO) for both directions */
#define PKT_MS 5000                        /* one packet may NAK this long before we give up */

static inline uint8_t rd8(uintptr_t a) { return *(volatile uint8_t *)a; }
static inline void wr8(uintptr_t a, uint8_t v) { *(volatile uint8_t *)a = v; }
static inline uint16_t rd16(uintptr_t a) { return *(volatile uint16_t *)a; }
static inline void wr16(uintptr_t a, uint16_t v) { *(volatile uint16_t *)a = v; }

static char err[96] = "not started", name[40];
static uint32_t residue;                   /* the last command's CSW data residue */
static int found, speed, mp0 = 8, ep_in, ep_out, mp_in, mp_out, iface;
static uint32_t nsect, tag;

static void fail(const char *s, int code)
{
	char *p = str_cat(err, s);
	if (code) { p = str_cat(p, " ("); p = str_u(p, (unsigned)(code < 0 ? -code : code)); str_cat(p, ")"); }
	logf("usbms: %s\n", err);
}
const char *usbms_error(void) { return err; }
const char *usbms_name(void) { return name; }
int usbms_found(void) { return found; }
uint32_t usbms_sectors(void) { return nsect; }
static uint8_t spd_bits(void) { return speed == 3 ? 0x40 : speed == 2 ? 0x80 : 0xC0; }

/* ---- the port ---- */
static void port_up(void)
{
	wr32(0x02001A70, rd32(0x02001A70) | (1u << 31) | (1u << 30));   /* USB0_CLK: PHY clock on, out of reset */
	wr32(0x02001A8C, rd32(0x02001A8C) | (1u << 8) | (1u << 24));    /* USB_BGR: USBOTG0 gate, reset released */
	udelay(1000);
	wr32(USB0 + 0x410, (rd32(USB0 + 0x410) | 0x20) & ~0x08u);       /* PHY: VBUSVLDEXT on, SIDDQ off */
	wr32(USB0 + 0x420, rd32(USB0 + 0x420) | 1);                     /* PHY to the OTG controller */
	wr32(0x02000098, (rd32(0x02000098) & ~(0xFu << 8)) | (1u << 8)); /* PD18 output */
	wr32(0x020000A0, rd32(0x020000A0) | (1u << 18));                 /* PD18 high: VBUS on */
	/* host session, as carplay.c's host_start() */
	wr8(POWER, 0x20);
	wr8(VEND0, 0);
	wr8(INTRUSBE, 0);
	wr8(DEVCTL, 0);
	udelay(100000);
	uint32_t iscr = rd32(ISCR) & ~(0x70u);
	iscr = (iscr & ~((3u << 14) | (3u << 12))) | (2u << 14) | (3u << 12) | (1u << 17) | (1u << 16);
	wr32(ISCR, iscr);
	udelay(100000);
	wr8(INTRUSB, rd8(INTRUSB));
	wr8(DEVCTL, 0x01);
}

/* ---- endpoint 0 ---- */
static int wait0(uint16_t clear, uint16_t set, int ms)
{
	uint32_t t0 = millis();
	for (;;) {
		uint16_t c = rd16(CSR0);
		if (c & (H0_RXSTALL | H0_ERROR | H0_NAKTIMEOUT)) { wr16(CSR0, 0); return -(int)c; }
		if (set ? (c & set) : !(c & clear)) return 0;
		if ((int)(millis() - t0) > ms) { wr16(CSR0, 0); return -1000; }
	}
}

static void ep0_addr(int addr)
{
	wr8(INDEX, 0);
	wr8(TXFUNCADDR, (uint8_t)addr); wr8(TXHUBADDR, 0); wr8(TXHUBPORT, 0);
	wr8(TXTYPE, spd_bits());
	wr8(TXINTERVAL, 16);
}

static int ctrl(int addr, const uint8_t setup[8], uint8_t *buf, int len)
{
	ep0_addr(addr);
	for (int i = 0; i < 8; i++) wr8(FIFO(0), setup[i]);
	wr16(CSR0, H0_SETUPPKT | H0_TXPKTRDY);
	int e = wait0(H0_TXPKTRDY, 0, 500);
	if (e) return e;
	int got = 0;
	if (setup[0] & 0x80) {
		while (got < len) {
			wr16(CSR0, H0_REQPKT);
			if ((e = wait0(0, H0_RXPKTRDY, 500))) return e;
			int k = rd16(COUNT0);
			for (int i = 0; i < k; i++) { uint8_t b = rd8(FIFO(0)); if (got + i < len) buf[got + i] = b; }
			wr16(CSR0, 0);
			got += k;
			if (k < mp0) break;
		}
		wr16(CSR0, H0_STATUSPKT | H0_TXPKTRDY);          /* status: a zero-length OUT */
		if ((e = wait0(H0_TXPKTRDY, 0, 500))) return e;
	} else {
		wr16(CSR0, H0_STATUSPKT | H0_REQPKT);            /* status: a zero-length IN (no OUT data stages here) */
		if ((e = wait0(0, H0_RXPKTRDY, 2000))) return e;
	}
	wr16(CSR0, 0);
	return got < len ? got : len;
}

static int get_desc(int addr, int type, uint8_t *buf, int len)
{
	uint8_t s[8] = { 0x80, 6, 0, (uint8_t)type, 0, 0, (uint8_t)len, (uint8_t)(len >> 8) };
	return ctrl(addr, s, buf, len);
}

/* ---- bulk, on our endpoint 1 ---- */
static void bulk_setup(void)
{
	wr8(INDEX, EP);
	wr8(TXFUNCADDR, ADDR); wr8(TXHUBADDR, 0); wr8(TXHUBPORT, 0);
	wr16(TXMAXP, (uint16_t)mp_out);
	wr8(TXFIFOSZ, 6);                                    /* 2^(6+3) = 512 bytes */
	wr16(TXFIFOADD, 64 >> 3);
	wr8(TXTYPE, spd_bits() | 0x20 | (ep_out & 15));      /* bulk */
	wr8(TXINTERVAL, 0);                                  /* no NAK limit: our own timeout */
	wr16(TXCSR, HT_MODE | HT_CLRTOG);
	if (rd16(TXCSR) & HT_FIFONE) wr16(TXCSR, HT_MODE | HT_FLUSH);
	wr8(RXFUNCADDR, ADDR); wr8(RXHUBADDR, 0); wr8(RXHUBPORT, 0);
	wr16(RXMAXP, (uint16_t)mp_in);
	wr8(RXFIFOSZ, 6);
	wr16(RXFIFOADD, (64 + 512) >> 3);
	wr8(RXTYPE, spd_bits() | 0x20 | (ep_in & 15));
	wr8(RXINTERVAL, 0);
	wr16(RXCSR, HR_CLRTOG);
	if (rd16(RXCSR) & HR_RXPKTRDY) wr16(RXCSR, HR_FLUSH);
	wr8(INDEX, 0);
}

enum { B_OK = 0, B_STALL = -1, B_ERR = -2, B_TIMEOUT = -3 };

static int bulk_out(const uint8_t *p, int n)
{
	wr8(INDEX, EP);
	for (int off = 0; off < n; ) {
		int k = n - off < mp_out ? n - off : mp_out, i = 0;
		const uint8_t *q = p + off;
		if (!((uintptr_t)q & 3)) for (; i + 4 <= k; i += 4) wr32(FIFO(EP), *(const uint32_t *)(q + i));
		for (; i < k; i++) wr8(FIFO(EP), q[i]);
		wr16(TXCSR, HT_MODE | HT_TXPKTRDY);
		uint32_t t0 = millis();
		for (;;) {
			uint16_t c = rd16(TXCSR);
			if (c & (HT_ERROR | HT_RXSTALL | HT_NAKTIMEOUT)) {
				wr16(TXCSR, HT_MODE | HT_FLUSH);
				wr16(TXCSR, HT_MODE);
				return c & HT_RXSTALL ? B_STALL : B_ERR;
			}
			if (!(c & HT_TXPKTRDY)) break;
			if (millis() - t0 > PKT_MS) { wr16(TXCSR, HT_MODE | HT_FLUSH); wr16(TXCSR, HT_MODE); return B_TIMEOUT; }
		}
		off += k;
	}
	return B_OK;
}

static int bulk_in(uint8_t *p, int n, int *got)
{
	wr8(INDEX, EP);
	*got = 0;
	while (*got < n) {
		wr16(RXCSR, HR_REQPKT);
		uint32_t t0 = millis();
		uint16_t c;
		for (;;) {
			c = rd16(RXCSR);
			if (c & (HR_ERROR | HR_RXSTALL | HR_NAKTIMEOUT)) { wr16(RXCSR, 0); return c & HR_RXSTALL ? B_STALL : B_ERR; }
			if (c & HR_RXPKTRDY) break;
			if (millis() - t0 > PKT_MS) { wr16(RXCSR, 0); return B_TIMEOUT; }
		}
		int k = rd16(RXCOUNT), i = 0, room = n - *got;
		uint8_t *q = p + *got;
		if (!((uintptr_t)q & 3)) for (; i + 4 <= k && i + 4 <= room; i += 4) *(uint32_t *)(q + i) = rd32(FIFO(EP));
		for (; i < k; i++) { uint8_t b = rd8(FIFO(EP)); if (i < room) q[i] = b; }
		wr16(RXCSR, 0);
		*got += k < room ? k : room;
		if (k < mp_in) break;                            /* short packet: the transfer ends */
	}
	return B_OK;
}

static int clear_halt(int ep)
{
	uint8_t s[8] = { 0x02, 1, 0, 0, (uint8_t)ep, 0, 0, 0 };   /* CLEAR_FEATURE(ENDPOINT_HALT) */
	int e = ctrl(ADDR, s, 0, 0);
	wr8(INDEX, EP);
	if (ep & 0x80) wr16(RXCSR, HR_CLRTOG); else wr16(TXCSR, HT_MODE | HT_CLRTOG);
	wr8(INDEX, 0);
	return e;
}

static void reset_recovery(void)
{
	uint8_t s[8] = { 0x21, 0xFF, 0, 0, (uint8_t)iface, 0, 0, 0 };   /* Bulk-Only Mass Storage Reset */
	ctrl(ADDR, s, 0, 0);
	clear_halt(ep_in);
	clear_halt(ep_out);
}

/* ---- Bulk-Only Transport ---- */
static uint8_t cbw[32], csw[16] __attribute__((aligned(4)));

/* 0 ok, 1 the command failed (status 1: ask REQUEST SENSE), <0 transport trouble */
static int bot(const uint8_t *cb, int cblen, int in, void *data, uint32_t len)
{
	memset(cbw, 0, sizeof cbw);
	cbw[0] = 'U'; cbw[1] = 'S'; cbw[2] = 'B'; cbw[3] = 'C';
	tag++;
	cbw[4] = (uint8_t)tag; cbw[5] = (uint8_t)(tag >> 8); cbw[6] = (uint8_t)(tag >> 16); cbw[7] = (uint8_t)(tag >> 24);
	cbw[8] = (uint8_t)len; cbw[9] = (uint8_t)(len >> 8); cbw[10] = (uint8_t)(len >> 16); cbw[11] = (uint8_t)(len >> 24);
	cbw[12] = in ? 0x80 : 0;
	cbw[14] = (uint8_t)cblen;
	memcpy(cbw + 15, cb, cblen);
	int e = bulk_out(cbw, 31);
	if (e) { reset_recovery(); return -10 + e; }
	if (len) {
		int got;
		e = in ? bulk_in(data, (int)len, &got) : bulk_out(data, (int)len);
		if (e == B_STALL) clear_halt(in ? ep_in : ep_out);
		else if (e) { reset_recovery(); return -20 + e; }
	}
	int got = 0;
	e = bulk_in(csw, 13, &got);
	if (e == B_STALL) { clear_halt(ep_in); e = bulk_in(csw, 13, &got); }
	if (e || got != 13 || csw[0] != 'U' || csw[1] != 'S' || csw[2] != 'B' || csw[3] != 'S' ||
	    (csw[4] | csw[5] << 8 | csw[6] << 16 | (uint32_t)csw[7] << 24) != tag) { reset_recovery(); return -30 + e; }
	if (csw[12] == 2) { reset_recovery(); return -40; }   /* phase error */
	residue = csw[8] | csw[9] << 8 | csw[10] << 16 | (uint32_t)csw[11] << 24;
	return csw[12] ? 1 : 0;
}

static uint8_t sense[20];
static int scsi(const uint8_t *cb, int cblen, int in, void *data, uint32_t len)
{
	int r = bot(cb, cblen, in, data, len);
	if (r == 1) {
		uint8_t rs[6] = { 0x03, 0, 0, 0, 18, 0 };         /* REQUEST SENSE */
		bot(rs, 6, 1, sense, 18);
	}
	return r;
}

static uint8_t xbuf[64] __attribute__((aligned(4)));

static int rw10(uint8_t op, uint32_t lba, void *buf, unsigned count)
{
	while (count) {
		unsigned n = count > 128 ? 128 : count;
		uint8_t cb[10] = { op, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba, 0, (uint8_t)(n >> 8), (uint8_t)n, 0 };
		int r = scsi(cb, 10, op == 0x28, buf, n * 512);
		if (r || residue) r = scsi(cb, 10, op == 0x28, buf, n * 512);   /* once more */
		if (!r && residue) r = -50;                       /* fewer bytes than asked */
		if (r) { fail(op == 0x28 ? "read failed" : "write failed", r); return -1; }
		lba += n; count -= n; buf = (uint8_t *)buf + n * 512;
	}
	return 0;
}
int usbms_read(uint32_t lba, void *buf, unsigned count) { return rw10(0x28, lba, buf, count); }
int usbms_write(uint32_t lba, const void *buf, unsigned count) { return rw10(0x2A, lba, (void *)buf, count); }

/* ---- bring-up ---- */
static uint8_t cfgd[512];

int usbms_open(uint32_t wait_ms)
{
	err[0] = name[0] = 0; nsect = 0; speed = 2; mp0 = 8; found = 0;
	port_up();
	uint32_t t0 = millis();
	for (;;) {                                           /* a device: CONN, or the session sees one */
		uint8_t u = rd8(INTRUSB);
		if (u) wr8(INTRUSB, u);
		if ((u & 0x10) || (rd8(DEVCTL) & 0x60)) break;
		if (millis() - t0 > wait_ms) { fail("no USB stick", 0); return -1; }
		udelay(10000);
	}
	found = 1;
	udelay(200000);                                      /* let it settle */
	wr8(POWER, rd8(POWER) | 0x20 | 0x08);                /* bus reset, 50 ms */
	udelay(50000);
	wr8(POWER, rd8(POWER) & ~0x08);
	udelay(20000);
	speed = (rd8(POWER) & 0x10) ? 3 : (rd8(DEVCTL) & 0x20) ? 1 : 2;
	if (speed == 1) { fail("a low-speed device, not a stick", 0); return -1; }
	int e = get_desc(0, 1, cfgd, 8);
	if (e < 8) { fail("no device descriptor", e); return -1; }
	mp0 = cfgd[7] ? cfgd[7] : 8;
	uint8_t sa[8] = { 0x00, 5, ADDR, 0, 0, 0, 0, 0 };
	if ((e = ctrl(0, sa, 0, 0))) { fail("SET_ADDRESS failed", e); return -1; }
	udelay(10000);
	if ((e = get_desc(ADDR, 1, cfgd, 18)) != 18) { fail("no device descriptor", e); return -1; }
	if (cfgd[4] == 9) { fail("that's a hub: plug the stick in directly", 0); return -1; }
	if ((e = get_desc(ADDR, 2, cfgd, 9)) != 9) { fail("no configuration", e); return -1; }
	int total = cfgd[2] | cfgd[3] << 8;
	if (total > (int)sizeof cfgd) total = sizeof cfgd;
	if ((e = get_desc(ADDR, 2, cfgd, total)) < 9) { fail("no configuration", e); return -1; }
	if (e < total) total = e;
	int cfgval = cfgd[5], ours = 0;
	ep_in = ep_out = 0;
	for (int i = 0; i + 2 <= total && cfgd[i] >= 2; i += cfgd[i]) {
		const uint8_t *d = cfgd + i;
		if (d[1] == 4) {
			if (ep_in && ep_out) break;                  /* the first mass-storage interface wins */
			ours = d[5] == 8 && d[6] == 6 && d[7] == 0x50;
			iface = d[2];
		} else if (d[1] == 5 && ours && (d[3] & 3) == 2) {
			int mp = d[4] | (d[5] & 7) << 8;
			if (d[2] & 0x80) { ep_in = d[2]; mp_in = mp; } else { ep_out = d[2]; mp_out = mp; }
		}
	}
	if (!ep_in || !ep_out) { fail("not a USB stick (no mass-storage interface)", 0); return -1; }
	if (mp_in > 512 || mp_out > 512) { fail("odd packet size", mp_in); return -1; }
	uint8_t sc[8] = { 0x00, 9, (uint8_t)cfgval, 0, 0, 0, 0, 0 };
	if ((e = ctrl(ADDR, sc, 0, 0))) { fail("SET_CONFIGURATION failed", e); return -1; }
	bulk_setup();
	tag = 0x5EED0000;

	uint8_t inq[6] = { 0x12, 0, 0, 0, 36, 0 };
	if (scsi(inq, 6, 1, xbuf, 36)) { fail("INQUIRY failed", 0); return -1; }
	{
		char *p = name;
		for (int i = 8; i < 32; i++) { char ch = (char)xbuf[i]; if (ch < 32 || ch > 126) ch = ' '; if (ch != ' ' || (p > name && p[-1] != ' ')) *p++ = ch; }
		while (p > name && p[-1] == ' ') p--;
		*p = 0;
	}
	t0 = millis();
	for (;;) {                                           /* ready: some sticks take a few seconds */
		uint8_t tur[6] = { 0 };
		if (!scsi(tur, 6, 0, 0, 0)) break;
		if (millis() - t0 > 6000) { fail("the stick never became ready", sense[12]); return -1; }
		udelay(100000);
	}
	uint8_t rc[10] = { 0x25 };
	int r = scsi(rc, 10, 1, xbuf, 8);
	if (r) r = scsi(rc, 10, 1, xbuf, 8);
	if (r) { fail("READ CAPACITY failed", r); return -1; }
	uint32_t last = (uint32_t)xbuf[0] << 24 | xbuf[1] << 16 | xbuf[2] << 8 | xbuf[3];
	uint32_t bl = (uint32_t)xbuf[4] << 24 | xbuf[5] << 16 | xbuf[6] << 8 | xbuf[7];
	if (bl != 512) { fail("the stick's blocks aren't 512 bytes", bl); return -1; }
	nsect = last + 1;
	logf("usbms: %s, %u MB, %s speed, ep in %x/%u out %x/%u\n", name, nsect / 2048,
	     speed == 3 ? "high" : "full", ep_in, mp_in, ep_out, mp_out);
	return 0;
}

void usbms_close(void)
{
	wr8(DEVCTL, 0);                                      /* end the session; 5 V stays on */
}
