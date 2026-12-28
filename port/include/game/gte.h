/*
 * PC replacement for the decomp's include/gte.h, and for the macros that its
 * sources define for themselves: each is a call of the native geometry engine
 * (inline_c.h, port/src/psx/gte.c) in place of MIPS instructions.
 */
#ifndef GTE_H
#define GTE_H

#include "inline_c.h"

#define GTE_CMD(op) psx_gte_op((op) & 0x1FFFFFF)
#define GTE_CMD_B(op) GTE_CMD(op)

#define GTE_DEPTH_OVERFLOW 0x20000 /* flag: the depth did not fit (behind the camera or too far) */

/* a register from a value, from memory, and to them */
#define OB_MTC2(r, v) psx_gte_mtc2(r, (unsigned long)(v))
#define OB_LWC2(r, p) psx_gte_mtc2(r, *(unsigned long *)(p))
#define OB_MFC2(v, r) ((v) = psx_gte_mfc2(r))
#define OB_SWC2(r, p) (*(unsigned long *)(p) = psx_gte_mfc2(r))

/* ---- include/gte.h ---- */
#define gte_avsz4_b() GTE_CMD(0x4B68002E)
#define gte_dpcs_b() gte_dpcs()
#define gte_gpf12_b() gte_gpf12()
#define gte_nclip_b() gte_nclip()
#define gte_rtps_b() gte_rtps()
#define gte_rtpt_b() gte_rtpt()
#define gte_rtv0_b() gte_rtv0()
#define gte_lwIR1(p) OB_LWC2(9, p)
#define gte_lwIR2(p) OB_LWC2(10, p)
#define gte_ldir1(v) OB_MTC2(9, v)
#define gte_ldir2(v) OB_MTC2(10, v)
#define gte_ldir3(v) OB_MTC2(11, v)
#undef gte_lddp
#define gte_lddp(v) OB_MTC2(8, v)
#define gte_lddpm(p) OB_LWC2(8, p)
#define gte_ldlzc(v) OB_MTC2(30, v)
#define gte_readlzc(v) OB_MFC2(v, 31)
#define gte_ldrgb20(p) OB_LWC2(20, p)
#define gte_ldrgb21(p) OB_LWC2(21, p)
#define gte_ldrgb22(p) OB_LWC2(22, p)
#define gte_ldrgbc(v) OB_MTC2(6, v)
#define gte_ldcontrol(v, r) psx_gte_ctc2(r, (unsigned long)(v))
#define gte_readcontrol(v, r) ((v) = psx_gte_cfc2(r))
#define gte_stlvnl0(p) OB_SWC2(25, p)
#define gte_stlvnl1(p) OB_SWC2(26, p)
#define gte_stlvnl2(p) OB_SWC2(27, p)
#define gte_ldvxy0(p) OB_LWC2(0, p)
#define gte_ldvxy1(p) OB_LWC2(2, p)
#define gte_ldvxy2(p) OB_LWC2(4, p)
#define gte_ldvz1(v) OB_MTC2(3, v)
#define gte_ldvz2(v) OB_MTC2(5, v)
#define gte_ldvertex0(xy, z) (OB_LWC2(0, xy), OB_LWC2(1, z))
#define gte_ldvertex1(xy, z) (OB_LWC2(2, xy), OB_LWC2(3, z))
#define gte_ldvertex2(xy, z) (OB_LWC2(4, xy), OB_LWC2(5, z))

/* ---- src/inlines.h, src/main/helpers.h ---- */
#define gte_nop() ((void)0)
#define gte_read(v, r) OB_MFC2(v, r)
#define gte_readflag(v) ((v) = psx_gte_cfc2(31))
#define gte_ldVXY0(v) OB_MTC2(0, v)
#define gte_ldVZ0(v) OB_MTC2(1, v)
#define gte_ldVXY1(v) OB_MTC2(2, v)
#define gte_ldVZ1(v) OB_MTC2(3, v)
#define gte_ldVXY2(v) OB_MTC2(4, v)
#define gte_ldVZ2(v) OB_MTC2(5, v)
#define gte_ldvxy0r(v) OB_MTC2(0, v)
#define gte_ldvz0r(v) OB_MTC2(1, v)
#define gte_ldvxy1r(v) OB_MTC2(2, v)
#define gte_ldvz1r(v) OB_MTC2(3, v)
#define gte_ldIR1(v) OB_MTC2(9, v)
#define gte_ldIR2(v) OB_MTC2(10, v)
#define gte_ldIR3(v) OB_MTC2(11, v)
#define gte_ldIR1m(p) OB_LWC2(9, p)
#define gte_ldIR2m(p) OB_LWC2(10, p)
#define gte_ldMAC1(v) OB_MTC2(25, v)
#define gte_ldMAC2(v) OB_MTC2(26, v)
#define gte_ldMAC3(v) OB_MTC2(27, v)
#define gte_ldcontrol_r(v, r) gte_ldcontrol(v, r)
#define gte_lddp_r(v) OB_MTC2(8, v)
#define gte_stIR0(p) OB_SWC2(8, p)
#define gte_gpl12_b() gte_gpl12()

/* ---- a source file's own ---- */
#define gte_CR(v, r) gte_ldcontrol(v, r)
#define gte_ldmem(r, p) OB_LWC2(r, p)
#define gte_ldrot(v, r) gte_ldcontrol(v, r)
#define gte_ldir0(v) OB_MTC2(8, v)
#define gte_ldrgbc_r(v) OB_MTC2(6, v)
#define gte_ldsxy0m(p) psx_exact_lwc2(12, p)
#define gte_ldsxy1m(p) psx_exact_lwc2(13, p)
#define gte_ldsxy2m(p) OB_LWC2(14, p)
#undef gte_ldv3
#define gte_ldv3(p) psx_gte_ldv3c(p)
#define gte_lwVZ0(p) OB_LWC2(1, p)
#define gte_lwVZ2(p) OB_LWC2(5, p)
#define gte_readClean(v, r) OB_MFC2(v, r)
#define gte_sqr0_b() gte_sqr0()
#define gte_sqr12_b() gte_sqr12()
#define gte_stSZ3(p) OB_SWC2(19, p)
#define gte_stir1(p) OB_SWC2(9, p)
#define gte_stir2(p) OB_SWC2(10, p)
#define gte_stir3(p) OB_SWC2(11, p)
#define gte_stmac3(p) OB_SWC2(27, p)
#define gte_stsvmac(p)                             \
    (((short *)(p))[0] = (short)psx_gte_mfc2(25), \
     ((short *)(p))[1] = (short)psx_gte_mfc2(26), \
     ((short *)(p))[2] = (short)psx_gte_mfc2(27))
#define gte_stv0(p) (OB_SWC2(0, p), OB_SWC2(1, (char *)(p) + 4))
#define gte_stv1(p) (OB_SWC2(2, p), OB_SWC2(3, (char *)(p) + 4))
#define gte_stv2(p) (OB_SWC2(4, p), OB_SWC2(5, (char *)(p) + 4))

/* ---- the processor's own multiplication and division ---- */
static int ob_lo, ob_hi;
#define startMul(a, b) (ob_lo = (int)((unsigned int)(a) * (unsigned int)(b)))
#define readMul(r) ((r) = ob_lo)
static __inline void ob_divide(int a, int b)
{
    if (b == 0 || (b == -1 && a == (int)0x80000000))
    {
        /* the PS1 stops at these */
        ob_lo = b == 0 ? (a < 0 ? 1 : -1) : a;
        ob_hi = b == 0 ? a : 0;
        return;
    }
    ob_lo = a / b;
    ob_hi = a % b;
}
#define startDivide(a, b) ob_divide(a, b)
#define readQuotient(q) ((q) = ob_lo)
#define readRemainder(r) ((r) = ob_hi)

/* ---- the links of GPU packets (libgpu.h) ----
 * LWL and SWL at the third byte of a link: its 24 bits, from and to the top of
 * a word. */
#define PRIM_ADDR(prim) psx_tween_link(prim)
#define LWL(dst, mem) ((dst) = *(u_long *)(&(mem) - 2) << 8)
#define SWL(src, mem) (*(u_long *)(&(mem) - 2) = (*(u_long *)(&(mem) - 2) & 0xFF000000) | (u_long)(src) >> 8)

#endif /* GTE_H */
