/*
 * audio_out.c: the sound card. A thread keeps a few waveOut buffers queued
 * and fills each one as the device returns it.
 *
 * The sound itself is made in step with the game, as in the console: at each
 * vertical blank a 60th of a second of it, before the game's driver starts and
 * stops its next notes (psx_audio_vblank). So these begin exactly as far apart
 * as the game has them; made whenever the device wants more, the shots of a
 * burst came 58 to 93 ms after one another instead of 67. What is made waits
 * in a ring. When the game is held up, the thread makes what is missing.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>

#include "psx_internal.h"
#include "spu.h"

#define RATE    44100
#define FRAMES  256 /* per buffer: 5.8 ms */
#define BUFFERS 9

#define RING    4096
#define BLANK   (RATE / 59.94) /* what the game hears between two blanks */
#define AHEAD   1200           /* what should be in the ring after one: enough until the next */
#define TOO_FAR 2400           /* the game's blanks came in a bunch: wait */

static HWAVEOUT device;
static HANDLE done_event;
static WAVEHDR headers[BUFFERS];
static int16_t samples[BUFFERS][FRAMES * 2];
static FILE *capture; /* OMEGABOOST_WAV=<path>: also writes the output there */
static uint32_t captured;

static CRITICAL_SECTION lock; /* the ring; taken before the SPU's own */
static int started;
static int16_t ring[RING][2];
static uint32_t ring_read, ring_write; /* positions in frames */
static double blank_rest;              /* the part of a frame that is left over */

static void capture_header(void)
{
    uint32_t h[11] = {0x46464952, 36 + captured * 4, 0x45564157, 0x20746D66, 16, 0x00020001, RATE, RATE * 4,
                      0x00100004, 0x61746164, captured * 4};
    fseek(capture, 0, SEEK_SET);
    fwrite(h, 4, 11, capture);
    fseek(capture, 0, SEEK_END);
}

static void make(int frames)
{
    while (frames > 0)
    {
        int at = ring_write % RING, count = frames < RING - at ? frames : RING - at;

        spu_render(ring[at], count);
        ring_write += count;
        frames -= count;
    }
}

/* At each vertical blank, before the game's driver runs. The card's clock and the
 * game's are not quite the same: a few frames more or fewer keep the ring as full as it was. */
void psx_audio_vblank(void)
{
    double want;
    int ready;

    if (!started)
    {
        return;
    }
    EnterCriticalSection(&lock);
    ready = (int)(ring_write - ring_read);
    if (ready < TOO_FAR)
    {
        double more = (AHEAD - BLANK - ready) / 32;

        more = more > 24 ? 24 : more < -24 ? -24 : more;
        want = BLANK + more + blank_rest;
        blank_rest = want - (int)want;
        make((int)want);
    }
    LeaveCriticalSection(&lock);
}

static void fill(int i)
{
    int k, ready;

    EnterCriticalSection(&lock);
    ready = (int)(ring_write - ring_read);
    if (ready < FRAMES)
    {
        make(FRAMES - ready);
    }
    for (k = 0; k < FRAMES; k++, ring_read++)
    {
        samples[i][k * 2] = ring[ring_read % RING][0];
        samples[i][k * 2 + 1] = ring[ring_read % RING][1];
    }
    LeaveCriticalSection(&lock);
    if (capture != NULL)
    {
        fwrite(samples[i], 4, FRAMES, capture);
        captured += FRAMES;
        if (captured % (RATE / 2) < FRAMES)
        {
            capture_header();
            fflush(capture);
        }
    }
}

static DWORD WINAPI audio_thread(LPVOID unused)
{
    int i;

    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    for (i = 0; i < BUFFERS; i++)
    {
        fill(i);
        waveOutWrite(device, &headers[i], sizeof(WAVEHDR));
    }
    for (;;)
    {
        WaitForSingleObject(done_event, INFINITE);
        for (i = 0; i < BUFFERS; i++)
        {
            if (headers[i].dwFlags & WHDR_DONE)
            {
                headers[i].dwFlags &= ~WHDR_DONE;
                fill(i);
                waveOutWrite(device, &headers[i], sizeof(WAVEHDR));
            }
        }
    }
}

void psx_audio_start(void)
{
    WAVEFORMATEX fmt;
    int i;

    memset(&fmt, 0, sizeof(fmt));
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = 2;
    fmt.nSamplesPerSec = RATE;
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = 4;
    fmt.nAvgBytesPerSec = RATE * 4;
    if (getenv("OMEGABOOST_WAV") != NULL)
    {
        capture = fopen(getenv("OMEGABOOST_WAV"), "wb");
        if (capture != NULL)
        {
            capture_header();
        }
    }
    done_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (waveOutOpen(&device, WAVE_MAPPER, &fmt, (DWORD_PTR)done_event, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR)
    {
        psx_log("audio: no output device, running silent\n");
        return;
    }
    for (i = 0; i < BUFFERS; i++)
    {
        memset(&headers[i], 0, sizeof(WAVEHDR));
        headers[i].lpData = (LPSTR)samples[i];
        headers[i].dwBufferLength = sizeof(samples[i]);
        waveOutPrepareHeader(device, &headers[i], sizeof(WAVEHDR));
    }
    InitializeCriticalSection(&lock);
    started = 1;
    CreateThread(NULL, 0, audio_thread, NULL, 0, NULL);
    psx_log("audio: 44100 Hz stereo, %d ms buffering\n", (BUFFERS * FRAMES + AHEAD / 2) * 1000 / RATE);
}
