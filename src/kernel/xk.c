/* See xk.h. */
#include "kcommon.h"
#include "xk.h"

struct xk_table {
	u32 info, ioctl;
	u32 fn[][2];
};

extern void flush_image(void);

static inline struct xk_ctx *ctx_of(u64 base)
{
	return (struct xk_ctx *)(base + XK_CTX_OFF);
}

long xk_info(u64 pad, u64 buf, u64 base)
{
	struct xk_ctx *c = ctx_of(base);
	int ours = 0;
	long r;

	c->n_info++;
	if (pad && buf && U64(pad, 0) == DS5K_K(XK_VT)) {
		if (U64(pad, XK_OBJ_INFO) == XK_VIRTUAL)
			U64(pad, XK_OBJ_INFO) = XK_DS3;
		ours = U64(pad, XK_OBJ_INFO) == XK_DS3;
	}
	r = CALL3(DS5K_K(XK_OPD_INFO), pad, buf, 0);
	if (ours && !r) {                    /* the original leaves these four 0 */
		B8(buf, 10) = 0x05;
		B8(buf, 11) = 0x4C;
		B8(buf, 12) = 0x02;
		B8(buf, 13) = 0x68;
		c->n_changed++;
	}
	return r;
}

long xk_ioctl(u64 pad, u64 cmd, u64 buf, u64 len, u64 flag, u64 base)
{
	struct xk_ctx *c = ctx_of(base);
	u32 i;

	if ((u8)cmd == 0xB && buf && len >= 2) {
		for (i = 0; i < 8; i++)
			c->motor[i] = i < len ? B8(buf, i) : 0;
		c->rumble_len = (u32)len;
		sync();
		c->rumble_seq++;
		return 0;
	}
	if ((u8)cmd == 4 && buf && len == 1 && c->battery[0] == 1) {
		B8(buf, 0) = c->battery[1];
		return 0;
	}
	c->last_cmd = (u32)cmd;
	c->n_ioctl++;
	return CALL5(DS5K_K(XK_OPD_IOCTL), pad, cmd, buf, len, flag);
}

long xk_entry(u64 base, const struct xk_table *t)
{
	volatile u64 opd[3];
	struct xk_ctx *c;
	const volatile u32 *p;
	u64 n;
	u32 h, i, j;

	for (i = 0; t->fn[i][0]; i++) {
		p = (const volatile u32 *)DS5K_K(t->fn[i][0]);
		for (h = 0, j = 0; j < 16; j++)
			h = h * 31 + p[j];
		if (h != t->fn[i][1])
			return -3;
	}
	/* also refuses a second load */
	if (U64(DS5K_K(XK_VT_INFO), 0) != DS5K_K(XK_OPD_INFO) ||
	    U64(DS5K_K(XK_VT_IOCTL), 0) != DS5K_K(XK_OPD_IOCTL) ||
	    U64(DS5K_K(XK_OPD_INFO), 0) != DS5K_K(XK_FN_INFO) ||
	    U64(DS5K_K(XK_OPD_IOCTL), 0) != DS5K_K(XK_FN_IOCTL))
		return -2;

	/* own memory: webMAN's Unload frees the buffer we were loaded to */
	opd[0] = DS5K_K(XK_FN_ALLOC);
	opd[1] = DS5K_TOC;
	opd[2] = 0;
	sync();
	n = (u64)CALL3(opd, XK_SIZE, 0x27, 0);
	if (!n)
		return -4;
	for (i = 0; i < XK_CTX_OFF; i += 8)
		U64(n, i) = U64(base, i);
	for (; i < XK_SIZE; i += 8)
		U64(n, i) = 0;
	{
		register u64 r3 __asm__("r3") = n;
		__asm__ volatile("bl flush_image" : "+r"(r3) :: "r5", "r6", "ctr", "lr", "memory");
	}
	c = ctx_of(n);
	c->opd_info[0] = n + t->info;
	c->opd_info[1] = DS5K_TOC;
	c->opd_ioctl[0] = n + t->ioctl;
	c->opd_ioctl[1] = DS5K_TOC;
	c->magic = XK_MAGIC;
	sync();
	U64(DS5K_K(XK_VT_INFO), 0) = (u64)c->opd_info;
	U64(DS5K_K(XK_VT_IOCTL), 0) = (u64)c->opd_ioctl;
	sync();
	return 0;
}
