/*
 * libds.c: libds, the CD library with a queue of commands. The drive of cd.c
 * takes a command at once, so what is queued here is only the callbacks, which
 * come as interrupts and in order, as on the PS1.
 */
#include <string.h>

#include "libds.h"
#include "psx_internal.h"
#include "spu.h"

#define QUEUE 16

typedef struct
{
    DslCB func;
    double due;
    u_char result[8];
} Pending;

static Pending queue[QUEUE];
static volatile unsigned queued, delivered;
static int next_id;

int psx_ds_irq_pending(void)
{
    return queued != delivered && psx_time() >= queue[delivered % QUEUE].due;
}

/* cd.c: with its other interrupts */
void psx_ds_irq(void)
{
    while (psx_ds_irq_pending())
    {
        Pending p = queue[delivered % QUEUE];

        delivered++;
        p.func(CdlComplete, p.result);
    }
}

/* an id over 0, or 0 when the queue is full */
static int command(u_char com, u_char *param, DslCB func)
{
    u_char result[8] = {0};

    if (func != NULL && queued - delivered >= QUEUE)
    {
        return 0;
    }
    CdControl(com, param, result);
    if (func != NULL)
    {
        Pending *p = &queue[queued % QUEUE];

        p->func = func;
        p->due = psx_time() + 0.002;
        memcpy(p->result, result, sizeof(result));
        queued++;
        psx_irq_raise();
    }
    next_id = next_id % 0x7FFF + 1;
    return next_id;
}

int DsInit(void)
{
    delivered = queued;
    psx_spu_open_cd();
    return CdInit();
}

int DsReset(void)
{
    delivered = queued;
    return CdReset(0);
}

void DsFlush(void)
{
    delivered = queued;
    CdFlush();
}

int DsCommand(u_char com, u_char *param, DslCB func, int count)
{
    return command(com, param, func);
}

int DsPacket(u_char mode, DslLOC *pos, u_char com, DslCB func, int count)
{
    command(CdlSetmode, &mode, NULL);
    command(CdlSetloc, (u_char *)pos, NULL);
    return command(com, (u_char *)pos, func);
}

int DsControl(u_char com, u_char *param, u_char *result)
{
    return CdControl(com, param, result);
}

int DsControlB(u_char com, u_char *param, u_char *result)
{
    return CdControlB(com, param, result);
}

/* 0x80 is the drive's own level. The game always sends each channel to its own side. */
int DsMix(DslATV *vol)
{
    int left = vol->val0 + vol->val3, right = vol->val2 + vol->val1;

    spu_set_cd_mix(left, right);
    return 1;
}

int DsPosToInt(DslLOC *p)
{
    return CdPosToInt(p);
}

DslFILE *DsSearchFile(DslFILE *fp, char *name)
{
    return CdSearchFile(fp, name);
}

/* nbyte 0: all of it */
int DsReadFile(char *name, u_long *addr, int nbyte)
{
    DslFILE file;
    int size;

    if (CdSearchFile(&file, name) == NULL)
    {
        return 0;
    }
    size = nbyte != 0 ? nbyte : (int)file.size;
    CdControl(CdlSetloc, (u_char *)&file.pos, NULL);
    CdRead((size + 2047) / 2048, addr, CdlModeSpeed);
    next_id = next_id % 0x7FFF + 1;
    return next_id;
}

int DsReadSync(u_char *result)
{
    return CdReadSync(1, result);
}

int DsRead2(DslLOC *pos, int mode)
{
    CdControl(CdlSetloc, (u_char *)pos, NULL);
    return CdRead2(mode);
}
