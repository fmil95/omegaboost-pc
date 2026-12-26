/*
 * PC replacement for the PsyQ <libetc.h>: vertical sync, interrupt
 * callbacks and video mode. The host drives the 60 Hz frame clock.
 */
#ifndef PSX_LIBETC_H
#define PSX_LIBETC_H

#include <sys/types.h>
#include "psxapi.h"

PSX_DECLS_BEGIN

#define MODE_NTSC 0
#define MODE_PAL  1

/* the bits of PadRead() */
#define PADLup    (1 << 12)
#define PADLright (1 << 13)
#define PADLdown  (1 << 14)
#define PADLleft  (1 << 15)
#define PADRup    (1 << 4)
#define PADRright (1 << 5)
#define PADRdown  (1 << 6)
#define PADRleft  (1 << 7)
#define PADselect (1 << 8)
#define PADstart  (1 << 11)

PSXAPI int VSync(int mode);
PSXAPI int VSyncCallback(void (*f)(PSX_ANYARGS));
PSXAPI int VSyncCallbacks(int ch, void (*f)(PSX_ANYARGS));
PSXAPI int ResetCallback(void);
PSXAPI int StopCallback(void);
PSXAPI int RestartCallback(void);
PSXAPI int CheckCallback(void);
PSXAPI int SetIntrMask(int mask);
PSXAPI void *DMACallback(int channel, void (*func)(PSX_ANYARGS)); /* spu_regs.c */
PSXAPI long SetVideoMode(long mode);
PSXAPI long GetVideoMode(void);

PSX_DECLS_END

#endif /* PSX_LIBETC_H */
