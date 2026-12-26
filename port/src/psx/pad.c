/*
 * pad.c: controllers (libpad). The driver filled the buffers given to
 * PadInitDirect at each vertical blank; here keyboard, mouse and XInput state is
 * written there in the same format: status, id, active-low button bits,
 * then the sticks (right x, y, left x, y). An XInput controller is a
 * DualShock in analog mode, the keyboard alone a digital pad.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>
#include <stdlib.h>
#include <string.h>

#include "binds.h"
#include "libpad.h"
#include "psx_internal.h"
#include "psxpc.h"

/* PS1 button bits, as read from buffer bytes 2-3 (active low). */
enum
{
    PAD_SELECT = 0x0001,
    PAD_L3 = 0x0002,
    PAD_R3 = 0x0004,
    PAD_START = 0x0008,
    PAD_UP = 0x0010,
    PAD_RIGHT = 0x0020,
    PAD_DOWN = 0x0040,
    PAD_LEFT = 0x0080,
    PAD_L2 = 0x0100,
    PAD_R2 = 0x0200,
    PAD_L1 = 0x0400,
    PAD_R1 = 0x0800,
    PAD_TRIANGLE = 0x1000,
    PAD_CIRCLE = 0x2000,
    PAD_CROSS = 0x4000,
    PAD_SQUARE = 0x8000,
};

static u_char *pad_buf[2];
static int pad_started;

/* ---- keys, mouse buttons and controller buttons -------------------------------- */

/* Every input has a number: keys and the mouse as in binds.h, then each
 * controller's. binds[] says what they do (binds.c reads it from
 * omegaboost.ini). Escape, which cannot be given anything else, is Start in a
 * stage and Triangle elsewhere, as it was when it was pressed. */
#define PADS         4
#define PAD_INPUT(c) (KEY_INPUTS + (c) * JOY_INPUTS)
#define INPUTS       PAD_INPUT(PADS)
#define QUICK_BLANKS 5 /* a quick click lasts long enough for the game to see it */

static struct
{
    unsigned short input;
    unsigned char player, action;
} binds[2 * PLAYERS * ACTIONS * SLOTS];
static volatile int num_binds;
static Binds setup;
static volatile LONG held[INPUTS];
static volatile LONG quick[INPUTS];   /* blanks it still counts as held */
static volatile int escape_in_stage; /* was it pressed in one? */
static volatile LONG escapes;         /* psx_menu_quit */
static int has_keys[2];               /* a player with any key or mouse button */
static volatile unsigned playing_at;  /* when the game last said so, or 0 */

static const unsigned button_bits[ACTIONS] = {
    PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_SQUARE, PAD_CROSS, PAD_CIRCLE,
    PAD_TRIANGLE, PAD_L1, PAD_R1, PAD_L2, PAD_R2, PAD_START, PAD_SELECT};

static void load_binds(void)
{
    int d, p, a, s, n = 0;

    if (num_binds != 0)
    {
        return;
    }
    binds_load(&setup, psx_ini_path());
    for (d = 0; d < 2; d++)
    {
        for (p = 0; p < PLAYERS; p++)
        {
            for (a = 0; a < ACTIONS; a++)
            {
                for (s = 0; s < SLOTS; s++)
                {
                    int in = setup.in[d][p][a][s];

                    if (in == 0 || (d == DEV_JOY && setup.controller[p] == 0))
                    {
                        continue;
                    }
                    if (d == DEV_KEYS)
                    {
                        has_keys[p] = 1;
                    }
                    binds[n].input = (unsigned short)(d == DEV_KEYS ? in : PAD_INPUT(setup.controller[p] - 1) + in);
                    binds[n].player = (unsigned char)p;
                    binds[n].action = (unsigned char)a;
                    n++;
                }
            }
        }
    }
    num_binds = n;
}

static void press(int input)
{
    if (held[input])
    {
        return;
    }
    held[input] = 1;
    if (input == VK_ESCAPE)
    {
        escape_in_stage = playing_at != 0 && psx_vblank_count - playing_at < 15;
    }
}

static void release(int input)
{
    held[input] = 0;
}

/* button: Windows' code for it, VK_LBUTTON and so on */
void psx_pad_mouse(int button, int down)
{
    if (down)
    {
        press(button);
        quick[button] = QUICK_BLANKS;
    }
    else
    {
        release(button);
    }
}

/* notches: away from the player is positive */
void psx_pad_wheel(int notches)
{
    int input = notches > 0 ? KEY_WHEEL_UP : KEY_WHEEL_DOWN;

    for (notches = abs(notches); notches > 0; notches--)
    {
        press(input);
        release(input);
        quick[input] = QUICK_BLANKS;
    }
}

/* ---- piloting with the mouse (mouse_pilot=1, mouse_invert=, mouse_speed=) ------------------------------------- */

/* What the mouse moved tilts the left stick, as far as it goes for a fast move. The
 * game has each tilt for one frame, and what that did not use up is for the next
 * ones, so that how far the ship turns is how far the mouse moved. */
#define TILT_STEP 16  /* the game rounds a stick down to these */
#define FULL_TILT 112
#define MIN_TILT  48  /* and takes less than this for one at rest */
#define TILT      5  /* for one step of the mouse, with mouse_speed=10.0 */
#define MOST_LEFT (FULL_TILT * 8) /* what is left turns the ship for 8 frames at most */
#define PULL      60 /* steps of the mouse towards the player that stop the ship */
#define PULL_LEAK 2  /* at each blank it takes back this many: slow aiming does not count */
#define TAP_BLANKS 10 /* a direction tapped twice in this time dodges, on a pad without sticks */

static CRITICAL_SECTION mouse_lock;
static int mouse_pilot = -1, mouse_invert;
static int mouse_speed; /* in hundredths of the fastest */
static int mouse_x, mouse_y; /* moved and not used yet, in hundredths of a tilt */
static int tilt_x, tilt_y;   /* what the game's next frame has */
static volatile unsigned flying_at; /* when a frame of a stage last ran, not paused, or 0 */
static volatile int pulled; /* how far the mouse came down with its right button held */
static int braking;         /* and that was far enough */
static volatile unsigned direction_at; /* when a direction was last held, or 0 */

/* called before the window and the game start */
void psx_pad_init(void)
{
    double speed;

    InitializeCriticalSection(&mouse_lock);
    mouse_pilot = psx_setting("mouse_pilot", 0) != 0;
    mouse_invert = psx_setting("mouse_invert", 0) != 0;
    speed = psx_setting_number("mouse_speed", 10);
    /* over 10 it is a percentage, from an older launcher */
    mouse_speed = (int)((speed > 10 ? speed : speed * 10) + 0.5);
    mouse_speed = mouse_speed < 1 ? 1 : mouse_speed > 1000 ? 1000 : mouse_speed;
}

int psx_pad_mouse_pilot(void)
{
    return mouse_pilot > 0;
}

static int flying(void)
{
    return flying_at != 0 && psx_vblank_count - flying_at < 10;
}

int psx_pad_piloting(void)
{
    return mouse_pilot > 0 && flying();
}

static int within(int v, int most)
{
    return v < -most ? -most : v > most ? most : v;
}

/* The mouse moved: right and down are positive. */
void psx_pad_move(int x, int y)
{
    if (!psx_pad_piloting())
    {
        return;
    }
    pulled = held[VK_RBUTTON] || quick[VK_RBUTTON] > 0 ? within(max(pulled + within(y, 10000), 0), PULL) : 0;
    if (!mouse_invert)
    {
        y = -y; /* the game's own stick is an aircraft's: up is down */
    }
    EnterCriticalSection(&mouse_lock);
    mouse_x = within(mouse_x + within(x, 10000) * TILT * mouse_speed, MOST_LEFT * 100);
    mouse_y = within(mouse_y + within(y, 10000) * TILT * mouse_speed, MOST_LEFT * 100);
    LeaveCriticalSection(&mouse_lock);
}

static void forget_mouse(void)
{
    EnterCriticalSection(&mouse_lock);
    mouse_x = mouse_y = tilt_x = tilt_y = 0;
    LeaveCriticalSection(&mouse_lock);
}

static int round_tilt(int v)
{
    return (v + (v < 0 ? -TILT_STEP / 2 : TILT_STEP / 2)) / TILT_STEP * TILT_STEP;
}

/* The stick for the next frame, at each blank until the game has it. 0 when it is at rest. */
static int tilt_stick(u_char *x, u_char *y)
{
    int most, tilted;

    EnterCriticalSection(&mouse_lock);
    tilt_x = mouse_x / 100;
    tilt_y = mouse_y / 100;
    most = max(abs(tilt_x), abs(tilt_y));
    if (most <= MIN_TILT / 2)
    {
        tilt_x = tilt_y = 0; /* until there is more */
    }
    else if (most < MIN_TILT || most > FULL_TILT)
    { /* the same way, by what the game sees */
        int to = most < MIN_TILT ? MIN_TILT : FULL_TILT;

        tilt_x = tilt_x * to / most;
        tilt_y = tilt_y * to / most;
    }
    /* what the rounding adds or leaves is made up for in the next frames */
    tilt_x = round_tilt(tilt_x);
    tilt_y = round_tilt(tilt_y);
    *x = (u_char)(128 + tilt_x);
    *y = (u_char)(128 + tilt_y);
    tilted = tilt_x != 0 || tilt_y != 0;
    LeaveCriticalSection(&mouse_lock);
    return tilted;
}

/* The game says that it is in a stage, once a frame, after it read the pad: Escape
 * pauses there and the mouse pilots, unless it is paused. */
void psx_playing(int paused)
{
    unsigned now = psx_vblank_count != 0 ? psx_vblank_count : 1;

    playing_at = now;
    flying_at = paused ? 0 : now;
    if (mouse_pilot <= 0)
    {
        return;
    }
    if (paused)
    {
        forget_mouse();
        return;
    }
    EnterCriticalSection(&mouse_lock);
    mouse_x -= tilt_x * 100;
    mouse_y -= tilt_y * 100;
    tilt_x = tilt_y = 0;
    LeaveCriticalSection(&mouse_lock);
}

/* The main menu asks this each frame: Escape twice closes the game. Returns
 * whether it waits for the second time. What was pressed before the menu
 * came up does not count. */
int psx_menu_quit(void)
{
    static unsigned asked_at, first_at;
    static int waiting;
    unsigned now = psx_vblank_count;
    LONG n = InterlockedExchange(&escapes, 0);

    if (now - asked_at > 15)
    {
        n = 0;
        waiting = 0;
    }
    asked_at = now;
    if (waiting && now - first_at > 180)
    {
        waiting = 0;
    }
    if (n >= 2 || (n == 1 && waiting))
    {
        psx_quit();
    }
    if (n == 1)
    {
        waiting = 1;
        first_at = now;
    }
    return waiting;
}

/* Lets go of every key, when the window loses the keyboard. */
void psx_pad_release(void)
{
    int i;

    for (i = 0; i < KEY_INPUTS; i++)
    {
        release(i);
    }
    forget_mouse();
}

/* platform.c passes left and right Shift and Ctrl apart */
void psx_pad_key(int vk, int down)
{
    if (vk <= 0 || vk > 255)
    {
        return;
    }
    if (!down)
    {
        release(vk);
        return;
    }
    if (vk == VK_ESCAPE && !held[vk])
    {
        InterlockedIncrement(&escapes);
    }
    press(vk);
}

/* A stick's position as the DualShock gave it: 0 to 255, 128 at rest. */
static u_char axis(int v, int invert)
{
    if (v > -6000 && v < 6000)
    {
        return 128;
    }
    v = 128 + (invert ? -v : v) / 256;
    return (u_char)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static u_char sticks[PADS][4]; /* as in the buffers */
static int connected[PADS];

/* What the players' controllers do since the last blank. */
static void read_controllers(void)
{
    static int absent[PADS]; /* asking for a missing controller is slow: not at every blank */
    int c, i;

    for (c = 0; c < PADS; c++)
    {
        XINPUT_STATE s;
        unsigned now = 0;

        if (setup.controller[0] != c + 1 || (absent[c] > 0 && --absent[c] > 0))
        {
            continue;
        }
        connected[c] = XInputGetState(c, &s) == ERROR_SUCCESS;
        if (connected[c])
        {
            now = binds_joystick(&s);
            sticks[c][0] = axis(s.Gamepad.sThumbRX, 0);
            sticks[c][1] = axis(s.Gamepad.sThumbRY, 1);
            sticks[c][2] = axis(s.Gamepad.sThumbLX, 0);
            sticks[c][3] = axis(s.Gamepad.sThumbLY, 1);
        }
        else
        {
            absent[c] = 120;
        }
        for (i = 1; i < JOY_INPUTS; i++)
        {
            if (now >> i & 1)
            {
                press(PAD_INPUT(c) + i);
            }
            else
            {
                release(PAD_INPUT(c) + i);
            }
        }
    }
}

/* A player's sticks. A direction that was given something to do does only that. */
static void read_sticks(int player, int c, u_char out[4])
{
    int i;

    memcpy(out, sticks[c], 4);
    for (i = 0; i < num_binds; i++)
    {
        int in = binds[i].input - PAD_INPUT(c);

        if (binds[i].player != player || in < JOY_LS_UP || in >= JOY_INPUTS)
        {
            continue;
        }
        switch (in)
        {
            case JOY_RS_LEFT: case JOY_RS_RIGHT: out[0] = 128; break;
            case JOY_RS_UP: case JOY_RS_DOWN: out[1] = 128; break;
            case JOY_LS_LEFT: case JOY_LS_RIGHT: out[2] = 128; break;
            default: out[3] = 128; break;
        }
    }
}

/* The PS1 buttons that a player's inputs are. */
static unsigned bound_buttons(int player)
{
    unsigned bits = 0;
    int i;

    for (i = 0; i < num_binds; i++)
    {
        int in = binds[i].input, a = binds[i].action;

        if (binds[i].player != player || !(held[in] || quick[in] > 0))
        {
            continue;
        }
        bits |= button_bits[a];
    }
    if (player == 0 && held[VK_ESCAPE])
    {
        bits |= escape_in_stage ? PAD_START : PAD_TRIANGLE;
    }
    return bits;
}

/* The right mouse button with a down key, or with the mouse moved down, is the stop
 * button as well, in a stage. It ends with either key, or when the mouse moves back up. */
static unsigned brake(unsigned bits)
{
    int i, down = 0;

    if (!flying() || !(held[VK_RBUTTON] || quick[VK_RBUTTON] > 0))
    {
        pulled = braking = 0;
        return bits;
    }
    for (i = 0; i < num_binds; i++)
    {
        int in = binds[i].input;

        down |= binds[i].player == 0 && button_bits[binds[i].action] == PAD_DOWN && in < KEY_INPUTS &&
                (held[in] || quick[in] > 0);
    }
    if (pulled >= PULL)
    {
        braking = 1;
    }
    else if (pulled == 0)
    {
        braking = 0;
    }
    else if (!braking)
    {
        pulled = max(pulled - PULL_LEAK, 0);
    }
    if (down)
    {
        bits &= ~PAD_DOWN; /* it does not turn the ship meanwhile */
    }
    return down || braking ? bits | PAD_R1 : bits;
}

/* Scripted input for testing: OMEGABOOST_INPUT="900+10=START,1500+5=CROSS"
 * holds START on pad 1 from vertical blank 900 for 10 blanks, and so on.
 * Pad 2's are written 2START; a script with any plugs pad 2 in. MRIGHT and so on
 * move the mouse by 4 at each blank, and #83 is a key or a mouse button by its number
 * in binds.h. */
#define MOUSE_RIGHT 0x10000
#define MOUSE_LEFT  0x20000
#define MOUSE_DOWN  0x40000
#define MOUSE_UP    0x80000
static const struct
{
    const char *name;
    unsigned bit;
} button_names[] = {
    {"SELECT", PAD_SELECT}, {"START", PAD_START},       {"UP", PAD_UP},         {"RIGHT", PAD_RIGHT},
    {"DOWN", PAD_DOWN},     {"LEFT", PAD_LEFT},         {"L2", PAD_L2},         {"R2", PAD_R2},
    {"L1", PAD_L1},         {"R1", PAD_R1},             {"TRIANGLE", PAD_TRIANGLE}, {"CIRCLE", PAD_CIRCLE},
    {"CROSS", PAD_CROSS},   {"SQUARE", PAD_SQUARE},     {"MRIGHT", MOUSE_RIGHT}, {"MLEFT", MOUSE_LEFT},
    {"MDOWN", MOUSE_DOWN},  {"MUP", MOUSE_UP},
};

static unsigned scripted_buttons(int port, int *plugged)
{
    static const char *script;
    static int loaded;
    const char *p;
    unsigned bits = 0;

    if (!loaded)
    {
        loaded = 1;
        script = getenv("OMEGABOOST_INPUT");
    }
    for (p = script; p != NULL && *p != 0;)
    {
        char *end;
        unsigned long at = strtoul(p, &end, 10), len = 1;
        size_t n;
        int i, pad;

        if (*end == '+')
        {
            len = strtoul(end + 1, &end, 10);
        }
        if (*end != '=')
        {
            break;
        }
        p = end + 1;
        pad = 0;
        if (*p == '2')
        {
            pad = 1;
            p++;
        }
        if (pad == port)
        {
            *plugged = 1;
        }
        n = strcspn(p, ",");
        i = *p == '#' ? atoi(p + 1) : 0;
        if (i > 0 && i < KEY_INPUTS && psx_vblank_count >= at && psx_vblank_count < at + len)
        {
            quick[i] = 1;
        }
        for (i = 0; i < (int)(sizeof(button_names) / sizeof(button_names[0])); i++)
        {
            if (pad == port && strlen(button_names[i].name) == n && _strnicmp(p, button_names[i].name, n) == 0 &&
                psx_vblank_count >= at && psx_vblank_count < at + len)
            {
                bits |= button_names[i].bit;
            }
        }
        p += n;
        if (*p == ',')
        {
            p++;
        }
    }
    return bits;
}

/* ---- vibration ------------------------------------------------------------ */

static unsigned char *act_data[2]; /* the game's, read at every blank */
static int act_len[2];
static unsigned char act_align[2][6] = {{0, 1, 255, 255, 255, 255}, {0, 1, 255, 255, 255, 255}};

/* Motor 0 is the DualShock's small one (on or off), motor 1 the large one
 * (its speed): XInput's right and left motors. */
static void vibrate(int port, int controller)
{
    static WORD was[2][2];
    XINPUT_VIBRATION v = {0, 0};
    int i;

    for (i = 0; act_data[port] != NULL && i < act_len[port] && i < 6; i++)
    {
        if (act_align[port][i] == 0 && act_data[port][i] != 0)
        {
            v.wRightMotorSpeed = 0x8000;
        }
        if (act_align[port][i] == 1)
        {
            v.wLeftMotorSpeed = (WORD)(act_data[port][i] * 257);
        }
    }
    if (v.wLeftMotorSpeed != was[port][0] || v.wRightMotorSpeed != was[port][1])
    {
        was[port][0] = v.wLeftMotorSpeed;
        was[port][1] = v.wRightMotorSpeed;
        XInputSetState(controller, &v);
    }
}

void PadSetAct(int port, unsigned char *data, int len)
{
    port = (port >> 4) & 1;
    act_len[port] = len;
    act_data[port] = data;
}

int PadSetActAlign(int port, unsigned char *data)
{
    memcpy(act_align[(port >> 4) & 1], data, 6);
    return 1;
}

/* ---- the buffers ------------------------------------------------------------ */

/* The mouse is the left stick while it moves. The directions of the D-pad go before it,
 * and are a pad's without sticks: only there does tapping one twice dodge. */
static void pilot(u_char *b, unsigned bits, int there)
{
    u_char x, y;

    if (bits & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT))
    {
        direction_at = psx_vblank_count != 0 ? psx_vblank_count : 1;
    }
    if (direction_at != 0 && psx_vblank_count - direction_at < TAP_BLANKS)
    {
        forget_mouse();
        b[1] = 0x41;
        return;
    }
    if (tilt_stick(&x, &y))
    {
        if (!there)
        {
            b[4] = b[5] = 128;
        }
        b[1] = 0x73;
        b[6] = x;
        b[7] = y;
    }
}

/* Hardware thread, each vertical blank. */
void psx_pad_vblank(void)
{
    int port, i;

    if (!pad_started)
    {
        return;
    }
    read_controllers();
    for (port = 0; port < 2; port++)
    {
        u_char *b = pad_buf[port];
        int c = port < PLAYERS ? setup.controller[port] - 1 : -1;
        int there = c >= 0 && connected[c], plugged = port == 0 || has_keys[port];
        unsigned bits;

        if (b == NULL)
        {
            continue;
        }
        if (there)
        {
            vibrate(port, c);
        }
        b[1] = there ? 0x73 : 0x41;
        bits = scripted_buttons(port, &plugged);
        bits |= bound_buttons(port);
        if (!there && !plugged)
        {
            b[0] = 0xFF;
            continue;
        }
        if (there)
        {
            read_sticks(port, c, &b[4]);
        }
        if (bits & (MOUSE_RIGHT | MOUSE_LEFT | MOUSE_DOWN | MOUSE_UP))
        {
            psx_pad_move((bits & MOUSE_RIGHT ? 4 : 0) - (bits & MOUSE_LEFT ? 4 : 0),
                         (bits & MOUSE_DOWN ? 4 : 0) - (bits & MOUSE_UP ? 4 : 0));
        }
        if (port == 0)
        {
            bits = brake(bits);
        }
        if (port == 0 && psx_pad_piloting())
        {
            pilot(b, bits, there);
        }
        b[2] = (u_char)~bits;
        b[3] = (u_char)(~bits >> 8);
        b[0] = 0x00;
    }
    for (i = 0; i < INPUTS; i++)
    {
        if (quick[i] > 0)
        {
            quick[i]--;
        }
    }
}

void PadInitDirect(unsigned char *pad1, unsigned char *pad2)
{
    load_binds();
    pad_buf[0] = pad1;
    pad_buf[1] = pad2;
    pad1[0] = pad2[0] = 0xFF;
}

void PadStartCom(void)
{
    pad_started = 1;
}

void PadStopCom(void)
{
    pad_started = 0;
}

void PadStop(void)
{
    pad_started = 0;
}

/* The controllers are known as soon as they are there. A digital one has no motors. */
int PadGetState(int port)
{
    const u_char *b = pad_buf[(port >> 4) & 1];

    if (b == NULL || b[0] != 0)
    {
        return PadStateDiscon;
    }
    return b[1] == 0x41 ? PadStateFindCTP1 : PadStateStable;
}
