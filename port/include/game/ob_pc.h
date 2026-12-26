/*
 * ob_pc.h: forced into every game source of the PC build (CMakeLists.txt).
 *
 * The PS1 game used fixed addresses for four things; each has a native object
 * here instead, and the decomp's PSX_ macros turn the addresses that its code is
 * written with into places in them:
 *  - RAM from 0x80110000 on, one big buffer: files are loaded there (the
 *    overlays at 0x80120000, a model at 0x801164F8), and the heap comes after;
 *  - the scratchpad, 1 KB of fast RAM used for temporaries;
 *  - the hardware registers, of which only the sound chip's do something
 *    (port/src/psx/spu_regs.c).
 * The overlays' own code and data are linked in, all of them: ob_glue.cpp picks
 * the running one.
 */
#ifndef OB_PC_H
#define OB_PC_H

#include <malloc.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "include_asm.h"
#define INCLUDE_ASM_H /* the decomp's own include_asm.h stays out */
#include <strings.h>
#include <libgte.h>
#include <libgpu.h>
#include <libetc.h>
#include <libapi.h>
#include <libcd.h>
#include <libds.h>
#include <libpad.h>
#include <libmcrd.h>
#include <libpress.h>
#include "psxpc.h" /* psx_spu_sync, psx_spu_transfer */

/* names of the C runtime's that the game declares in its own way */
#define exit    psx_exit
#define strcpy  psx_strcpy
#define strcmp  psx_strcmp
#define strlen  psx_strlen
#define memcpy  psx_memcpy
#define memset  psx_memset
#define printf  psx_printf
#define sprintf psx_sprintf
#define rand    psx_rand
#define srand   psx_srand

#ifndef TRUE
#define TRUE  1
#define FALSE 0
#endif

#define OB_RAM_BASE 0x80110000u
#define OB_RAM_SIZE (0x80200000u - OB_RAM_BASE)

#ifdef __cplusplus
extern "C" {
#endif
/* libc.c */
__declspec(dllimport) char *psx_strcpy(char *to, const char *from);
__declspec(dllimport) int psx_strcmp(const char *a, const char *b);
__declspec(dllimport) unsigned int psx_strlen(const char *s);
__declspec(dllimport) void *psx_memcpy(void *to, const void *from, size_t n);
__declspec(dllimport) void psx_exit();
__declspec(dllimport) void *psx_memset(void *p, int c, size_t n);
extern __declspec(align(16)) unsigned char ob_ram[OB_RAM_SIZE];
extern __declspec(align(16)) unsigned char ob_scratchpad[0x400];
extern __declspec(align(16)) unsigned char ob_io[0x1000];
extern int ob_no_ram[5];
/* Makes the overlay of this path ("\S1\S1.BIN;1") the running one, its data as on the disc. */
void ob_overlay_load(const char *path);
/* The BIOS's Japanese font, for the message that a copied disc gets: there is no such check here. */
#define Krom2RawAdd(code) ((code), 0)
#ifdef __cplusplus
}
#endif

#define PSX_RAM(addr)  ((unsigned int)&ob_ram[(addr) - OB_RAM_BASE])
#define PSX_SPAD(addr) ((unsigned int)&ob_scratchpad[(addr) - 0x1F800000u])
#define PSX_IO(addr)   ((unsigned int)&ob_io[(addr) - 0x1F801000u])

/* Is it an address in what was loaded, and not an offset? On the PS1 the sign tells: it is set in every address. */
#define OB_IS_LOADED(p) ((unsigned int)(p) - (unsigned int)ob_ram < OB_RAM_SIZE)

/* the main executable's names for places in RAM */
#ifndef D_80120000 /* an overlay has its own */
#define D_80120000 (*(int *)PSX_RAM(0x80120000))
#endif
#define D_801164F8 (*(int *)PSX_RAM(0x801164F8))
#define OB_MODEL(addr) ((unsigned char *)PSX_RAM(addr))
#define D_80116508 OB_MODEL(0x80116508)
#define D_80116B98 OB_MODEL(0x80116B98)
#define D_801177CC OB_MODEL(0x801177CC)
#define D_80117BC4 OB_MODEL(0x80117BC4)
#define D_80117E8C OB_MODEL(0x80117E8C)
#define D_8011832C OB_MODEL(0x8011832C)
#define D_801184A0 OB_MODEL(0x801184A0)
#define D_8011884C OB_MODEL(0x8011884C)
#define D_801189C0 OB_MODEL(0x801189C0)
#define D_80118D74 OB_MODEL(0x80118D74)
#define D_80118ED8 OB_MODEL(0x80118ED8)
#define D_80119800 OB_MODEL(0x80119800)
#define D_80119FCC OB_MODEL(0x80119FCC)
#define D_8011A678 OB_MODEL(0x8011A678)
#define D_8011A7DC OB_MODEL(0x8011A7DC)
#define D_8011AFA8 OB_MODEL(0x8011AFA8)
#define D_8011B654 OB_MODEL(0x8011B654)

/* 0x60 bytes before D_800A7C70: the first three matrices are in the scratchpad */
#define D_800A7C10 (&D_800A7C70[-3])
/* past the end of RAM: written, never read */
#define D_80400000 (ob_no_ram[0])
#define D_80400010 (ob_no_ram[4])

#ifndef __cplusplus
/* nothing is constant: arrays are filled in from the disc at the start */
#define const
#define __inline__ __inline
#define __attribute__(x)
#define alloca _alloca
#endif

#endif
