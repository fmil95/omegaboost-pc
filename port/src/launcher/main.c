/*
 * launcher.exe: picks the video settings, writes them to omegaboost.ini and starts
 * omegaboost.exe.
 *
 * omegaboost.ini keys written here (the game reads them in platform.c):
 *   disc=PATH of the Omega Boost (USA) .cue or .bin, or of a folder with it: the disk
 *     folder next to the launcher at first (../psx/disc.c). Asked for when it is not found
 *   display=windowed | fullscreen | borderless | horplus: full screen, and wider in the levels
 *   resolution=WIDTHxHEIGHT@HZ
 *   renderer=software | hardware
 *   fps_limit=30 | 60: the game's own steps, or a picture between every two of them too
 *   antialias=0 | 2 | 4 | 8: samples a pixel (hardware renderer)
 *   scale=0 (auto) | 1..8: the hardware renderer's internal resolution
 *   skip_intros=0 | 1 | 2: start with the intros, at the title, or in a zone
 *   first_step=0..16: that zone, as a step of the campaign (D_8001232C in the decomp's game.c)
 *   continues=0..99: how many a new game has
 *   scaling=nearest | bilinear: how the picture is stretched to the window
 *   filter=off | bilinear: the textures, with the hardware renderer
 *   stable_geometry=0 | 1: exact vertices and perspective textures (hardware renderer)
 *   mouse_pilot=0 | 1: moving the mouse steers, like the directions (../psx/pad.c)
 *   mouse_invert=0 | 1: moving it up turns the ship down
 *   mouse_speed=5.0..10.0
 * and those of the controls (controls.c, ../psx/binds.c).
 * Every other line of the file is kept as it is.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../psx/binds.h"
#include "../psx/disc.h"
#include "controls.h"
#include "update.h"

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' "  \
                        "version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' " \
                        "language='*'\"")
#pragma comment(lib, "comdlg32.lib")

enum
{
    ID_DISPLAY = 100,
    ID_RESOLUTION,
    ID_FPS,
    ID_SCALING,
    ID_RENDERER,
    ID_SCALE,
    ID_DITHER,
    ID_VSYNC,
    ID_FILTER,
    ID_ANTIALIAS,
    ID_STABLE,
    ID_KEYS,
    ID_JOYSTICK,
    ID_SKIP,
    ID_LEVEL,
    ID_MOUSE,
    ID_INVERT,
    ID_SPEED,
    ID_UPDATE,
    ID_PLAY,
    ID_CONTINUES
};

static const char *const display_keys[] = {"fullscreen", "horplus", "borderless", "windowed"};
static const char *const display_names[] = {"Fullscreen", "Hor+", "Borderless", "Windowed"};
#define DISPLAYS 4
static const char *const renderer_keys[] = {"software", "hardware"};
static const char *const renderer_names[] = {"Software", "Direct3D 11"};
static const char *const scaling_keys[] = {"nearest", "bilinear"};
static const char *const scaling_names[] = {"Nearest", "Bilinear"};
static const char *const filter_keys[] = {"off", "bilinear"};
static const char *const filter_names[] = {"Off", "Bilinear"};
static const char *const antialias_keys[] = {"0", "2", "4", "8"};
static const char *const antialias_names[] = {"Off", "x2", "x4", "x8"};
static const char *const skip_keys[] = {"0", "1", "2"};
static const char *const skip_names[] = {"Don't Skip", "Skip to Title", "Skip to Zone"};
#define SKIP_TO_GAME 2
/* the campaign's steps that are zones; the others are its briefings and movies */
static const char *const level_keys[] = {"1", "2", "4", "5", "7", "9", "11", "12", "14"};
static const char *const level_names[] = {"1st Zone", "2nd Zone", "3rd Zone", "4th Zone", "5th Zone",
                                          "6th Zone", "7th Zone", "8th Zone", "9th Zone"};
#define LEVELS 9
static const char *const scale_keys[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8"};
static const char *const fps_names[] = {"30 FPS", "60 FPS"};
static const char *const fps_keys[] = {"30", "60"};
static const char *const scale_names[] = {"Auto", "1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};

typedef struct Mode
{
    int w, h, hz;
} Mode;

static Mode modes[512];
static int mode_count;

static char ini_path[MAX_PATH];
static char exe_dir[MAX_PATH];
/* mouse_speed=, in tenths */
#define SLOWEST 50
#define FASTEST 100
#define DEFAULT_DISPLAY 2 /* Borderless */
#define CONTINUES 5
#define MOST_CONTINUES 99
#define TITLE "Omega Boost"

static HWND display_box, resolution_box, fps_box, renderer_box, scale_box;
static HWND dither_check, vsync_check, stable_check;
static HWND continues_text, continues_spin;
static HWND skip_box, level_box, mouse_check, invert_check, speed_label, speed_bar, speed_text;
static HWND version_text, update_button, play_button;
static int starting; /* the game was started and its window is not there yet */
static int updating; /* 1: looking for an update, 2: installing it */
static HWND scaling_box, filter_box, antialias_box;
static HFONT ui_font;
static int dpi = 96;

static int scale(int v)
{
    return MulDiv(v, dpi, 96);
}

/* ---- display modes ------------------------------------------------------- */

static int mode_cmp(const void *a, const void *b)
{
    const Mode *x = a, *y = b;

    if (x->w != y->w)
        return y->w - x->w;
    if (x->h != y->h)
        return y->h - x->h;
    return y->hz - x->hz;
}

/* The modes the primary display offers in 32-bit colour, largest first. */
static void list_modes(void)
{
    DEVMODEA dm;
    DWORD i;
    int j;

    for (i = 0;; i++)
    {
        memset(&dm, 0, sizeof(dm));
        dm.dmSize = sizeof(dm);
        if (!EnumDisplaySettingsExA(NULL, i, &dm, 0))
        {
            break;
        }
        if (dm.dmBitsPerPel != 32 || dm.dmPelsWidth < 640 || dm.dmPelsHeight < 480)
        {
            continue;
        }
        for (j = 0; j < mode_count; j++)
        {
            if (modes[j].w == (int)dm.dmPelsWidth && modes[j].h == (int)dm.dmPelsHeight &&
                modes[j].hz == (int)dm.dmDisplayFrequency)
            {
                break;
            }
        }
        if (j == mode_count && mode_count < (int)(sizeof(modes) / sizeof(modes[0])))
        {
            modes[mode_count].w = dm.dmPelsWidth;
            modes[mode_count].h = dm.dmPelsHeight;
            modes[mode_count].hz = dm.dmDisplayFrequency;
            mode_count++;
        }
    }
    qsort(modes, mode_count, sizeof(Mode), mode_cmp);
}

/* ---- omegaboost.ini ------------------------------------------------------------ */

static void ini_get(const char *key, char *out, int size)
{
    char line[1024];
    size_t n = strlen(key);
    FILE *f = fopen(ini_path, "r");

    out[0] = 0;
    if (f == NULL)
    {
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL)
    {
        if (strncmp(line, key, n) == 0 && line[n] == '=')
        {
            char *e;
            strncpy(out, line + n + 1, size - 1);
            out[size - 1] = 0;
            e = out + strlen(out);
            while (e > out && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' '))
            {
                *--e = 0;
            }
        }
    }
    fclose(f);
}

/* Rewrites omegaboost.ini with the video keys set, other lines kept. */
static int checked(HWND c)
{
    return SendMessageA(c, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

/* The key of a dropdown's selection, the first when there is none. */
static const char *picked(HWND box, const char *const *keys)
{
    int i = (int)SendMessageA(box, CB_GETCURSEL, 0, 0);

    return keys[i < 0 ? 0 : i];
}

/* what is in its box, or the game's own when that is empty */
static int continues(void)
{
    BOOL bad = FALSE;
    int n = (int)SendMessageA(continues_spin, UDM_GETPOS32, 0, (LPARAM)&bad);

    return bad ? CONTINUES : n;
}

static int ini_save(const char *disc, const char *display, const char *resolution, const char *renderer,
                    const char *scale_key)
{
    static char text[64 * 1024];
    char line[1024];
    size_t len = 0;
    int speed = (int)SendMessageA(speed_bar, TBM_GETPOS, 0, 0);
    FILE *f = fopen(ini_path, "r");

    text[0] = 0;
    if (f != NULL)
    {
        while (fgets(line, sizeof(line), f) != NULL)
        {
            if (strncmp(line, "disc=", 5) == 0 || strncmp(line, "display=", 8) == 0 || strncmp(line, "resolution=", 11) == 0 ||
                strncmp(line, "renderer=", 9) == 0 || strncmp(line, "scale=", 6) == 0 ||
                strncmp(line, "dither=", 7) == 0 ||
                strncmp(line, "vsync=", 6) == 0 || strncmp(line, "antialias=", 10) == 0 ||
                strncmp(line, "skip_intros=", 12) == 0 || strncmp(line, "first_step=", 11) == 0 ||
                strncmp(line, "mouse_pilot=", 12) == 0 || strncmp(line, "mouse_invert=", 13) == 0 ||
                strncmp(line, "mouse_speed=", 12) == 0 || strncmp(line, "fps_limit=", 10) == 0 ||
                strncmp(line, "continues=", 10) == 0 || strncmp(line, "scaling=", 8) == 0 ||
                strncmp(line, "filter=", 7) == 0 || strncmp(line, "stable_geometry=", 16) == 0)
            {
                continue;
            }
            if (len + strlen(line) + 2 >= sizeof(text))
            {
                break;
            }
            strcpy(text + len, line);
            len += strlen(line);
            if (len > 0 && text[len - 1] != '\n')
            {
                text[len++] = '\n';
                text[len] = 0;
            }
        }
        fclose(f);
    }
    f = fopen(ini_path, "w");
    if (f == NULL)
    {
        return 0;
    }
    fputs(text, f);
    if (disc[0] != 0)
    {
        fprintf(f, "disc=%s\n", disc);
    }
    fprintf(f, "display=%s\nresolution=%s\nrenderer=%s\nscale=%s\ndither=%d\nvsync=%d\n", display,
            resolution, renderer, scale_key, checked(dither_check), checked(vsync_check));
    fprintf(f, "scaling=%s\nfilter=%s\nantialias=%s\nstable_geometry=%d\n", picked(scaling_box, scaling_keys),
            picked(filter_box, filter_keys), picked(antialias_box, antialias_keys), checked(stable_check));
    fprintf(f, "skip_intros=%s\nfirst_step=%s\n", picked(skip_box, skip_keys), picked(level_box, level_keys));
    fprintf(f, "continues=%d\n", continues());
    fprintf(f, "fps_limit=%s\n", fps_keys[SendMessageA(fps_box, CB_GETCURSEL, 0, 0) == 1]);
    fprintf(f, "mouse_pilot=%d\nmouse_invert=%d\nmouse_speed=%d.%d\n", checked(mouse_check), checked(invert_check),
            speed / 10, speed % 10);
    fclose(f);
    return 1;
}

/* ---- window ------------------------------------------------------------------ */

static int find_key(const char *const *keys, int n, const char *value, int fallback)
{
    int i;

    for (i = 0; i < n; i++)
    {
        if (_stricmp(keys[i], value) == 0)
        {
            return i;
        }
    }
    return fallback;
}

/* Fills a dropdown and selects the value omegaboost.ini has for `key`, else `fallback`.
 * What is not in the file has the same value in the game (platform.c, the decomp's game.c). */
static void fill_box(HWND box, const char *const *names, const char *const *keys, int n, const char *key, const char *fallback)
{
    char value[64];
    int i;

    for (i = 0; i < n; i++)
    {
        SendMessageA(box, CB_ADDSTRING, 0, (LPARAM)names[i]);
    }
    ini_get(key, value, sizeof(value));
    SendMessageA(box, CB_SETCURSEL, find_key(keys, n, value, find_key(keys, n, fallback, 0)), 0);
}

static void update_enabled(void)
{
    int game = SendMessageA(skip_box, CB_GETCURSEL, 0, 0) == SKIP_TO_GAME;

    EnableWindow(level_box, game);
    EnableWindow(invert_check, checked(mouse_check));
    EnableWindow(speed_label, checked(mouse_check));
    EnableWindow(speed_bar, checked(mouse_check));
    EnableWindow(speed_text, checked(mouse_check));
    /* the software renderer draws at the PS1's own resolution */
    EnableWindow(scale_box, SendMessageA(renderer_box, CB_GETCURSEL, 0, 0) == 1);
    EnableWindow(stable_check, SendMessageA(renderer_box, CB_GETCURSEL, 0, 0) == 1);
    EnableWindow(filter_box, SendMessageA(renderer_box, CB_GETCURSEL, 0, 0) == 1);
    EnableWindow(antialias_box, SendMessageA(renderer_box, CB_GETCURSEL, 0, 0) == 1);
    /* the software renderer paints through GDI, which cannot wait for the refresh */
    EnableWindow(vsync_check, SendMessageA(renderer_box, CB_GETCURSEL, 0, 0) == 1);
}

/* In an older file it is a percentage: 50 to 100, which is the same as 5.0 to 10.0. */
static int speed_tenths(const char *value)
{
    double v = atof(value);

    return (int)((v > 10 ? v : v * 10) + 0.5);
}

static void show_speed(void)
{
    char text[16];
    int speed = (int)SendMessageA(speed_bar, TBM_GETPOS, 0, 0);

    snprintf(text, sizeof(text), "%d.%d", speed / 10, speed % 10);
    SetWindowTextA(speed_text, text);
}

static void fill_controls(void)
{
    char value[64];
    DEVMODEA cur;
    int i, sel = 0;
    Mode want = {0, 0, 0};

    for (i = 0; i < DISPLAYS; i++)
    {
        SendMessageA(display_box, CB_ADDSTRING, 0, (LPARAM)display_names[i]);
    }
    ini_get("display", value, sizeof(value));
    SendMessageA(display_box, CB_SETCURSEL, find_key(display_keys, DISPLAYS, value, DEFAULT_DISPLAY), 0);

    memset(&cur, 0, sizeof(cur));
    cur.dmSize = sizeof(cur);
    if (EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &cur))
    {
        want.w = cur.dmPelsWidth;
        want.h = cur.dmPelsHeight;
        want.hz = cur.dmDisplayFrequency;
        /* 30 or 60 pictures a second are uneven at a rate like 75 Hz (59 is 59.94) */
        for (i = 0; i < mode_count && want.hz % 60 != 0 && want.hz % 60 != 59; i++)
        {
            if (modes[i].w == want.w && modes[i].h == want.h && modes[i].hz == 60)
            {
                want.hz = 60;
            }
        }
    }
    ini_get("resolution", value, sizeof(value));
    if (value[0] != 0)
    {
        sscanf(value, "%dx%d@%d", &want.w, &want.h, &want.hz);
    }
    /* the saved mode, else the same size at any rate, else the largest */
    sel = -1;
    for (i = 0; i < mode_count; i++)
    {
        char text[64];
        snprintf(text, sizeof(text), "%d x %d @ %d Hz", modes[i].w, modes[i].h, modes[i].hz);
        SendMessageA(resolution_box, CB_ADDSTRING, 0, (LPARAM)text);
        if (modes[i].w == want.w && modes[i].h == want.h)
        {
            if (modes[i].hz == want.hz || sel < 0)
            {
                sel = i;
            }
        }
    }
    if (sel < 0)
    {
        sel = 0;
    }
    SendMessageA(resolution_box, CB_SETCURSEL, sel, 0);

    for (i = 0; i < 2; i++)
    {
        SendMessageA(renderer_box, CB_ADDSTRING, 0, (LPARAM)renderer_names[i]);
    }
    ini_get("renderer", value, sizeof(value));
    SendMessageA(renderer_box, CB_SETCURSEL, find_key(renderer_keys, 2, value, 1), 0); /* default: hardware */

    for (i = 0; i < 9; i++)
    {
        SendMessageA(scale_box, CB_ADDSTRING, 0, (LPARAM)scale_names[i]);
    }
    ini_get("scale", value, sizeof(value));
    SendMessageA(scale_box, CB_SETCURSEL, find_key(scale_keys, 9, value, 0), 0); /* default: auto */

    fill_box(fps_box, fps_names, fps_keys, 2, "fps_limit", "30");
    fill_box(scaling_box, scaling_names, scaling_keys, 2, "scaling", "nearest");
    fill_box(filter_box, filter_names, filter_keys, 2, "filter", "off");
    fill_box(antialias_box, antialias_names, antialias_keys, 4, "antialias", "8");

    ini_get("dither", value, sizeof(value));
    SendMessageA(dither_check, BM_SETCHECK, atoi(value) != 0 ? BST_CHECKED : BST_UNCHECKED, 0); /* default: off */
    ini_get("stable_geometry", value, sizeof(value));
    SendMessageA(stable_check, BM_SETCHECK, atoi(value) != 0 ? BST_CHECKED : BST_UNCHECKED, 0); /* default: off */
    ini_get("vsync", value, sizeof(value));
    SendMessageA(vsync_check, BM_SETCHECK, value[0] == '0' ? BST_UNCHECKED : BST_CHECKED, 0); /* default: on */

    fill_box(skip_box, skip_names, skip_keys, 3, "skip_intros", "0");
    fill_box(level_box, level_names, level_keys, LEVELS, "first_step", "1");
    ini_get("continues", value, sizeof(value));
    SendMessageA(continues_text, EM_SETLIMITTEXT, 2, 0);
    SendMessageA(continues_spin, UDM_SETRANGE32, 0, MOST_CONTINUES);
    SendMessageA(continues_spin, UDM_SETPOS32, 0, value[0] != 0 ? atoi(value) : CONTINUES); /* it keeps to its range */
    ini_get("mouse_pilot", value, sizeof(value));
    SendMessageA(mouse_check, BM_SETCHECK, atoi(value) != 0 ? BST_CHECKED : BST_UNCHECKED, 0); /* default: off */
    ini_get("mouse_invert", value, sizeof(value));
    SendMessageA(invert_check, BM_SETCHECK, atoi(value) != 0 ? BST_CHECKED : BST_UNCHECKED, 0); /* and this */
    ini_get("mouse_speed", value, sizeof(value));
    SendMessageA(speed_bar, TBM_SETRANGE, FALSE, MAKELPARAM(SLOWEST, FASTEST));
    SendMessageA(speed_bar, TBM_SETTICFREQ, 10, 0);
    SendMessageA(speed_bar, TBM_SETPAGESIZE, 0, 10);
    SendMessageA(speed_bar, TBM_SETPOS, TRUE, value[0] != 0 ? speed_tenths(value) : FASTEST); /* it keeps to its range */
    show_speed();
    update_enabled();
}

/* ---- disc image -------------------------------------------------------------- */

/* Says the disc image was not found and lets the player pick it. 0 if they gave up. */
static int ask_for_disc(HWND hwnd, char *disc, int size)
{
    OPENFILENAMEA ofn;
    char file[MAX_PATH];

    if (MessageBoxA(hwnd,
                    "Game data not found. Move your copy of Omega Boost to the disk folder, or choose OK to set it to a "
                    "specific path on your machine.",
                    TITLE, MB_ICONWARNING | MB_OKCANCEL) != IDOK)
    {
        return 0;
    }
    file[0] = 0;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = "PlayStation disc image (*.cue, *.bin)\0*.cue;*.bin\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof(file);
    ofn.lpstrTitle = "Find your Omega Boost (USA) disc image";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameA(&ofn))
    {
        return 0;
    }
    snprintf(disc, size, "%s", file);
    return 1;
}

/* disc= in omegaboost.ini, the disk folder when there is none. */
static void disc_setting(char *disc, int size)
{
    ini_get("disc", disc, size);
    if (disc[0] == 0)
    {
        snprintf(disc, size, "%s", DISC_FOLDER);
    }
}

/* Writes what the window has to omegaboost.ini. */
static int save_settings(HWND hwnd, const char *disc)
{
    char resolution[64];
    int d = (int)SendMessageA(display_box, CB_GETCURSEL, 0, 0);
    int m = (int)SendMessageA(resolution_box, CB_GETCURSEL, 0, 0);
    int r = (int)SendMessageA(renderer_box, CB_GETCURSEL, 0, 0);
    int s = (int)SendMessageA(scale_box, CB_GETCURSEL, 0, 0);

    if (r < 0)
    {
        r = 1;
    }
    if (s < 0)
    {
        s = 0;
    }

    if (m < 0 || m >= mode_count)
    {
        m = 0;
    }
    if (mode_count > 0)
    {
        snprintf(resolution, sizeof(resolution), "%dx%d@%d", modes[m].w, modes[m].h, modes[m].hz);
    }
    else
    {
        strcpy(resolution, "960x720@60");
    }
    if (!ini_save(disc, display_keys[d < 0 ? DEFAULT_DISPLAY : d], resolution, renderer_keys[r < 0 ? 0 : r], scale_keys[s < 0 ? 0 : s]))
    {
        MessageBoxA(hwnd, "Could not write omegaboost.ini.", TITLE, MB_ICONERROR | MB_OK);
        return 0;
    }
    return 1;
}

static void play(HWND hwnd)
{
    char disc[MAX_PATH];
    char exe[MAX_PATH];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;

    disc_setting(disc, sizeof(disc));
    while (!disc_find(exe_dir, disc, exe, sizeof(exe)))
    {
        if (!ask_for_disc(hwnd, disc, sizeof(disc)))
        {
            return;
        }
    }
    if (!save_settings(hwnd, disc))
    {
        return;
    }
    snprintf(exe, sizeof(exe), "%somegaboost.exe", exe_dir);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(exe, NULL, NULL, NULL, FALSE, 0, NULL, exe_dir, &si, &pi))
    {
        MessageBoxA(hwnd, "Could not start omegaboost.exe.", TITLE, MB_ICONERROR | MB_OK);
        return;
    }
    /* Stay up, and so in the foreground, until the game's window exists:
     * the game takes the foreground then, which Windows allows only while
     * the process that started it has it. Closing at once handed the
     * foreground back to the window behind (in fullscreen, where switching
     * the display mode takes a while), so keys went there: Enter in the
     * Explorer window the launcher was started from ran it again. */
    AllowSetForegroundWindow(pi.dwProcessId);
    starting = 1;
    {
        /* messages keep flowing meanwhile: the game's display mode change
         * waits for every window to take its WM_DISPLAYCHANGE */
        DWORD until = GetTickCount() + 10000;
        while ((LONG)(until - GetTickCount()) > 0)
        {
            MSG msg;
            HWND game;

            if (MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 50, QS_ALLINPUT) == WAIT_OBJECT_0)
            {
                break; /* the game quit */
            }
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
            game = FindWindowA("OmegaBoostPC", NULL);
            if (game != NULL && IsWindowVisible(game))
            {
                break;
            }
        }
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    starting = 0;
    DestroyWindow(hwnd);
}

/* ---- updates ------------------------------------------------------------------- */

static void set_updating(int to)
{
    updating = to;
    EnableWindow(update_button, to == 0);
    EnableWindow(play_button, to == 0);
    SetWindowTextA(update_button, to == 0 ? "Update" : to == 1 ? "Checking..." : "0%");
}

/* How the update goes (update.h). */
static void on_update(HWND hwnd, int what, int percent)
{
    char text[512];
    char disc[MAX_PATH];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;

    switch (what)
    {
        case UPDATE_CURRENT:
            MessageBoxA(hwnd, "You are already up to date.", TITLE, MB_ICONINFORMATION | MB_OK);
            break;
        case UPDATE_FOUND:
            if (MessageBoxA(hwnd, "There is a new version of the game available. Download?", TITLE, MB_ICONQUESTION | MB_YESNO) == IDYES)
            {
                set_updating(2);
                update_install(hwnd, exe_dir);
                return;
            }
            break;
        case UPDATE_PROGRESS:
            snprintf(text, sizeof(text), "%d%%", percent);
            SetWindowTextA(update_button, text);
            return;
        case UPDATE_DONE:
            disc_setting(disc, sizeof(disc));
            save_settings(hwnd, disc);
            snprintf(text, sizeof(text), "%slauncher.exe", exe_dir);
            memset(&si, 0, sizeof(si));
            si.cb = sizeof(si);
            if (CreateProcessA(text, NULL, NULL, NULL, FALSE, 0, NULL, exe_dir, &si, &pi))
            {
                AllowSetForegroundWindow(pi.dwProcessId);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            else
            {
                MessageBoxA(hwnd, "The update is installed. Start the launcher again.", TITLE, MB_ICONINFORMATION | MB_OK);
            }
            DestroyWindow(hwnd);
            return;
        case UPDATE_FAILED:
            MessageBoxA(hwnd, update_error(), TITLE, MB_ICONERROR | MB_OK);
            break;
    }
    set_updating(0);
}

static HWND add(HWND parent, const char *cls, const char *text, DWORD style, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExA(0, cls, text, WS_CHILD | WS_VISIBLE | style, scale(x), scale(y), scale(w), scale(h),
                             parent, (HMENU)(INT_PTR)id, GetModuleHandleA(NULL), NULL);
    SendMessageA(c, WM_SETFONT, (WPARAM)ui_font, TRUE);
    return c;
}

#define WIDTH   500
#define HEIGHT  638
#define GROUP_W (WIDTH - 24)

static void create_controls(HWND hwnd)
{
    const DWORD combo = CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP;
    const int lx = 24, cx = 120, cw = 356, row = 34;
    const int col2 = 228; /* the second column of checkboxes */
    int y = 40;

    add(hwnd, "BUTTON", "Video", BS_GROUPBOX, 12, 10, GROUP_W, 340, 0);
    add(hwnd, "STATIC", "Renderer", SS_LEFT, lx, y + 4, 90, 20, 0);
    renderer_box = add(hwnd, "COMBOBOX", "", combo, cx, y, cw, 200, ID_RENDERER);
    y += row;
    add(hwnd, "STATIC", "Display", SS_LEFT, lx, y + 4, 90, 20, 0);
    display_box = add(hwnd, "COMBOBOX", "", combo, cx, y, cw, 200, ID_DISPLAY);
    y += row;
    add(hwnd, "STATIC", "Resolution", SS_LEFT, lx, y + 4, 90, 20, 0);
    resolution_box = add(hwnd, "COMBOBOX", "", combo, cx, y, cw, 400, ID_RESOLUTION);
    y += row;
    add(hwnd, "STATIC", "FPS Limit", SS_LEFT, lx, y + 4, 90, 20, 0);
    fps_box = add(hwnd, "COMBOBOX", "", combo, cx, y, cw, 200, ID_FPS);
    y += row;
    add(hwnd, "STATIC", "Scaling", SS_LEFT, lx, y + 4, 90, 20, 0);
    scaling_box = add(hwnd, "COMBOBOX", "", combo, cx, y, cw, 200, ID_SCALING);
    y += row;
    add(hwnd, "STATIC", "Internal Reso", SS_LEFT, lx, y + 4, 90, 20, 0);
    scale_box = add(hwnd, "COMBOBOX", "", combo, cx, y, cw, 300, ID_SCALE);
    y += row;
    add(hwnd, "STATIC", "Filtering", SS_LEFT, lx, y + 4, 90, 20, 0);
    filter_box = add(hwnd, "COMBOBOX", "", combo, cx, y, cw, 200, ID_FILTER);
    y += row;
    add(hwnd, "STATIC", "Antialiasing", SS_LEFT, lx, y + 4, 90, 20, 0);
    antialias_box = add(hwnd, "COMBOBOX", "", combo, cx, y, cw, 200, ID_ANTIALIAS);
    y += row;
    stable_check = add(hwnd, "BUTTON", "Stable 3D", BS_AUTOCHECKBOX | WS_TABSTOP, lx, y + 2, 100, 20, ID_STABLE);
    vsync_check = add(hwnd, "BUTTON", "VSync", BS_AUTOCHECKBOX | WS_TABSTOP, 190, y + 2, 100, 20, ID_VSYNC);
    dither_check = add(hwnd, "BUTTON", "Dithering", BS_AUTOCHECKBOX | WS_TABSTOP, 356, y + 2, 100, 20, ID_DITHER);

    add(hwnd, "BUTTON", "Game", BS_GROUPBOX, 12, 360, GROUP_W, 226, 0);
    add(hwnd, "STATIC", "Controls", SS_LEFT, lx, 390, 90, 20, 0);
    add(hwnd, "BUTTON", "Keyboard and Mouse", BS_PUSHBUTTON | WS_TABSTOP, cx, 385, 174, 25, ID_KEYS);
    add(hwnd, "BUTTON", "Joystick", BS_PUSHBUTTON | WS_TABSTOP, cx + 182, 385, 174, 25, ID_JOYSTICK);
    add(hwnd, "STATIC", "Skip Intros", SS_LEFT, lx, 424, 90, 20, 0);
    skip_box = add(hwnd, "COMBOBOX", "", combo, cx, 420, cw, 200, ID_SKIP);
    add(hwnd, "STATIC", "Zone", SS_LEFT, lx, 458, 90, 20, 0);
    level_box = add(hwnd, "COMBOBOX", "", combo, cx, 454, cw, 340, ID_LEVEL);
    add(hwnd, "STATIC", "Continues", SS_LEFT, lx, 492, 90, 20, 0);
    continues_text = add(hwnd, "EDIT", "", WS_BORDER | WS_TABSTOP | ES_NUMBER | ES_CENTER, cx, 488, 60, 24, ID_CONTINUES);
    continues_spin = add(hwnd, UPDOWN_CLASSA, "", UDS_ALIGNRIGHT | UDS_SETBUDDYINT | UDS_ARROWKEYS | UDS_NOTHOUSANDS, 0, 0, 0, 0, 0);
    SendMessageA(continues_spin, UDM_SETBUDDY, (WPARAM)continues_text, 0);
    mouse_check = add(hwnd, "BUTTON", "Pilot Omega Boost with Mouse", BS_AUTOCHECKBOX | WS_TABSTOP, lx, 522, 210, 20, ID_MOUSE);
    invert_check = add(hwnd, "BUTTON", "Invert Mouse controls", BS_AUTOCHECKBOX | WS_TABSTOP, 260, 522, 200, 20, ID_INVERT);
    speed_label = add(hwnd, "STATIC", "Mouse Speed", SS_LEFT, lx, 552, 90, 20, 0);
    speed_bar = add(hwnd, TRACKBAR_CLASSA, "", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, cx - 8, 548, cw - 40, 30, ID_SPEED);
    speed_text = add(hwnd, "STATIC", "", SS_RIGHT, cx + cw - 44, 552, 44, 20, 0);

    version_text = add(hwnd, "STATIC", PORT_VERSION, SS_LEFT | SS_NOPREFIX, 14, 608, 200, 18, 0);
    update_button = add(hwnd, "BUTTON", "Update", BS_PUSHBUTTON | WS_TABSTOP, WIDTH - 200, 598, 90, 28, ID_UPDATE);
    play_button = add(hwnd, "BUTTON", "Play", BS_DEFPUSHBUTTON | WS_TABSTOP, WIDTH - 102, 598, 90, 28, ID_PLAY);
    fill_controls();
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
        case WM_CREATE:
            create_controls(hwnd);
            return 0;
        case WM_CLOSE:
            if (starting || updating == 2)
            {
                return 0; /* it closes by itself */
            }
            break;
        case WM_COMMAND:
            if (starting)
            {
                return 0; /* the second click of a double one started a second game */
            }
            if (updating && HIWORD(wp) == BN_CLICKED && !(LOWORD(wp) == IDCANCEL && updating == 1))
            {
                return 0;
            }
            switch (LOWORD(wp))
            {
                case ID_RENDERER:
                case ID_SKIP:
                    if (HIWORD(wp) == CBN_SELCHANGE)
                    {
                        update_enabled();
                    }
                    break;
                case ID_MOUSE:
                    update_enabled();
                    break;
                case ID_KEYS:
                case ID_JOYSTICK:
                    controls_window(hwnd, LOWORD(wp) == ID_KEYS ? DEV_KEYS : DEV_JOY, ini_path, ui_font, dpi);
                    break;
                case ID_UPDATE:
                    set_updating(1);
                    update_check(hwnd);
                    break;
                case ID_PLAY:
                case IDOK:
                    play(hwnd);
                    break;
                case IDCANCEL: /* Escape */
                    DestroyWindow(hwnd);
                    break;
            }
            return 0;
        case WM_HSCROLL:
            show_speed();
            return 0;
        case WM_UPDATE:
            on_update(hwnd, (int)wp, (int)lp);
            return 0;
        case WM_CTLCOLORSTATIC:
            SetBkMode((HDC)wp, TRANSPARENT);
            if ((HWND)lp == version_text)
            {
                SetTextColor((HDC)wp, GetSysColor(COLOR_GRAYTEXT));
            }
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASSA wc;
    NONCLIENTMETRICSA ncm;
    RECT rc;
    HWND hwnd;
    HDC dc;
    MSG msg;
    char *p;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

    (void)prev;
    (void)cmd;
    SetProcessDPIAware();
    dc = GetDC(NULL);
    dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);

    GetModuleFileNameA(NULL, exe_dir, sizeof(exe_dir));
    p = strrchr(exe_dir, '\\');
    if (p != NULL)
    {
        p[1] = 0;
    }
    snprintf(ini_path, sizeof(ini_path), "%somegaboost.ini", exe_dir);

    InitCommonControls();
    memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    ui_font = CreateFontIndirectA(&ncm.lfMessageFont);
    list_modes();

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = "OmegaBoostLauncher";
    RegisterClassA(&wc);

    SetRect(&rc, 0, 0, scale(WIDTH), scale(HEIGHT));
    AdjustWindowRect(&rc, style, FALSE);
    hwnd = CreateWindowA("OmegaBoostLauncher", TITLE, style, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
                         rc.bottom - rc.top, NULL, NULL, inst, NULL);
    update_clean(exe_dir);
    disc_make_folder(exe_dir);
    ShowWindow(hwnd, show);

    while (GetMessageA(&msg, NULL, 0, 0) > 0)
    {
        if (!IsDialogMessageA(hwnd, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    update_clean(exe_dir); /* the launcher before this one may still have been closing */
    return 0;
}
