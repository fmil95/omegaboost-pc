/* omegaboost.exe: starts the host (psx.dll) with the game's own main(). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ob_glue.h"
#include "psxpc.h"

extern "C" char __ImageBase; /* the start of this executable, from the linker */

extern "C" unsigned char ob_scratchpad[];

extern "C" int game_main(void);

/* libcd's flag that a sector interrupt came while the MDEC was writing.
 * Sectors are taken as they come here, so it stays 0. */
extern "C" unsigned long StCdIntrFlag = 0;

static void run(void)
{
    ob_start_data();
    game_main();
}

int main(int argc, char **argv)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)&__ImageBase;

    psx_tween_memory(&__ImageBase, ((const IMAGE_NT_HEADERS *)(&__ImageBase + dos->e_lfanew))->OptionalHeader.SizeOfImage,
        ob_scratchpad);
    return psx_main(argc, argv, run, &__ImageBase);
}
