/*
 * ob_glue.cpp: the running overlay, the memory that the game uses by address
 * (port/include/game/ob_pc.h), and what of its data comes from the disc.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "psxpc.h"
#include "game/ob_pc.h"
#include "ob_glue.h"

typedef void (*OverlayFn)(void);

typedef struct Overlay
{
    const char *name;
    const OverlayFn *calls;
    int *begin, *end;     /* its variables */
    unsigned char *clean; /* their initial values */
} Overlay;

typedef struct Asset
{
    const char *file;
    unsigned int offset, size;
    char *array;
} Asset;

typedef struct Pointer
{
    char *at, *to;
} Pointer;

#include "overlay_table.inc"
#include "start_data.inc"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

extern "C"
{

__declspec(align(16)) unsigned char ob_ram[OB_RAM_SIZE];
__declspec(align(16)) unsigned char ob_scratchpad[0x400];
__declspec(align(16)) unsigned char ob_io[0x1000];

int ob_no_ram[5];

/* what overlay_calls.asm jumps through */
OverlayFn ob_overlay_fn[OVERLAY_CALLS];

/* The game calls a function that the running overlay does not have. On the
 * PS1 that ran whatever code was at the address. */
static void missing(void)
{
    psx_log("overlay: call to a function the running overlay does not have\n");
}

/* The big arrays are not in the executable: they are in the game's files. */
static void read_assets(void)
{
    for (size_t i = 0; i < COUNT(assets); i++)
    {
        const Asset *a = &assets[i];
        char path[64];
        size_t n = strcspn(a->file, ".");

        /* the executable is at the top, an overlay in the folder of its name */
        if (strncmp(a->file, "SCUS", 4) == 0)
        {
            snprintf(path, sizeof(path), "\\%s;1", a->file);
        }
        else
        {
            snprintf(path, sizeof(path), "\\%.*s\\%s;1", (int)n, a->file, a->file);
        }
        if (!psx_read_disc_file(path, a->offset, a->array, a->size))
        {
            psx_fatal("%s cannot be read from the disc image. It has to be Omega Boost's American version (SCUS-94449).",
                a->file);
        }
    }
}

void ob_start_data(void)
{
    read_assets();
    for (size_t i = 0; i < COUNT(pointers); i++)
    {
        memcpy(pointers[i].at, &pointers[i].to, 4);
    }
    /* the overlays as they are on the disc, before any has run */
    for (size_t i = 0; i < COUNT(overlays); i++)
    {
        Overlay *o = &overlays[i];
        size_t size = (unsigned char *)o->end - (unsigned char *)o->begin;

        o->clean = (unsigned char *)malloc(size);
        memcpy(o->clean, o->begin, size);
    }
    psx_spu_attach(&ob_io[0xC00]);
}

/* Its variables as they are in the file on the disc: on the PS1, loading an
 * overlay brought them back. */
void ob_overlay_load(const char *path)
{
    const char *name = strrchr(path, '\\') + 1;
    size_t length = strcspn(name, ";");

    for (size_t i = 0; i < COUNT(overlays); i++)
    {
        Overlay *o = &overlays[i];

        if (strlen(o->name) == length && _strnicmp(o->name, name, length) == 0)
        {
            memcpy(o->begin, o->clean, (unsigned char *)o->end - (unsigned char *)o->begin);
            for (int k = 0; k < OVERLAY_CALLS; k++)
            {
                ob_overlay_fn[k] = o->calls[k] != NULL ? o->calls[k] : missing;
            }
            psx_log("overlay: %s\n", o->name);
            return;
        }
    }
    psx_log("overlay: %s is not known\n", path);
}

} /* extern "C" */
