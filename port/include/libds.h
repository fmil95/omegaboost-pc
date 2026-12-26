/*
 * PC replacement for the PsyQ <libds.h>: the queued CD library. It is native,
 * on the same drive as <libcd.h> (port/src/psx/libds.c, cd.c).
 */
#ifndef PSX_LIBDS_H
#define PSX_LIBDS_H

#include "libcd.h"

PSX_DECLS_BEGIN

typedef CdlCB DslCB;
typedef CdlLOC DslLOC;
typedef CdlATV DslATV;
typedef CdlFILE DslFILE;
typedef CdlFILTER DslFILTER;

PSXAPI int DsInit(void);
PSXAPI int DsReset(void);
PSXAPI void DsFlush(void);
PSXAPI int DsCommand(u_char com, u_char *param, DslCB func, int count);
PSXAPI int DsPacket(u_char mode, DslLOC *pos, u_char com, DslCB func, int count);
PSXAPI int DsControl(u_char com, u_char *param, u_char *result);
PSXAPI int DsControlB(u_char com, u_char *param, u_char *result);
PSXAPI int DsMix(DslATV *vol);
PSXAPI int DsPosToInt(DslLOC *p);
PSXAPI DslFILE *DsSearchFile(DslFILE *fp, char *name);
PSXAPI int DsReadFile(char *file, u_long *addr, int nbyte);
PSXAPI int DsReadSync(u_char *result);
PSXAPI int DsRead2(DslLOC *pos, int mode);

PSX_DECLS_END

#endif /* PSX_LIBDS_H */
