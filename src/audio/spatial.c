/*
 * Windows' spatial sound. See spatial.h. Concept of Love's spatial.cpp,
 * written in C.
 */
#ifdef _WIN32

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <spatialaudioclient.h>

#include "audio/spatial.h"

#include <SDL3/SDL.h>

#include <string.h>
#include <wchar.h>

#define CHANNELS 8

/* Our own copies: not every SDK's headers define them for C. */
static const GUID clsid_devices = { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
static const GUID iid_devices = { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
static const GUID iid_client = { 0xBBF8E066, 0xAAAA, 0x49BE, { 0x9A, 0x4D, 0xFD, 0x2A, 0x85, 0x8E, 0xA2, 0x7F } };
static const GUID iid_stream = { 0xBAB5F473, 0xB423, 0x477B, { 0x85, 0xF5, 0xB5, 0xA3, 0x32, 0xA0, 0x41, 0x53 } };

/* In the mix's order. */
static const AudioObjectType speakers[CHANNELS] = {
    AudioObjectType_FrontLeft, AudioObjectType_FrontRight, AudioObjectType_FrontCenter, AudioObjectType_LowFrequency,
    AudioObjectType_BackLeft, AudioObjectType_BackRight, AudioObjectType_SideLeft, AudioObjectType_SideRight,
};

static void (*fill)(float *, int);
static SDL_Thread *thread;
static SDL_Semaphore *opened;       /* posted once, playing or not */
static bool started;
static SDL_AtomicInt quit, ended;

/* The default device's id (CoTaskMemFree), or NULL. */
static LPWSTR default_id(IMMDeviceEnumerator *all)
{
    IMMDevice *dev = NULL;
    LPWSTR id = NULL;

    if (FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(all, eRender, eConsole, &dev)))
        return NULL;
    if (FAILED(IMMDevice_GetId(dev, &id)))
        id = NULL;
    IMMDevice_Release(dev);
    return id;
}

static LPWSTR tried;                /* the default device at the last start (its thread, then the main one) */

bool loons_spatial_device_changed(void)
{
    bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));   /* or already, as SDL has it */
    IMMDeviceEnumerator *all = NULL;
    LPWSTR now = NULL;
    bool other;

    if (SUCCEEDED(CoCreateInstance(&clsid_devices, NULL, CLSCTX_ALL, &iid_devices, (void **)&all))) {
        now = default_id(all);
        IMMDeviceEnumerator_Release(all);
    }
    other = now && (!tried || wcscmp(now, tried) != 0);
    CoTaskMemFree(now);
    if (com)
        CoUninitialize();
    return other;
}

static ISpatialAudioObjectRenderStream *open_stream(IMMDeviceEnumerator *all, HANDLE event)
{
    IMMDevice *dev = NULL;
    ISpatialAudioClient *client = NULL;
    ISpatialAudioObjectRenderStream *s = NULL;
    SpatialAudioObjectRenderStreamActivationParams params;
    WAVEFORMATEX wf;
    PROPVARIANT blob;
    UINT32 dynamic = 0, mask = 0;
    HRESULT hr;

    if (FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(all, eRender, eConsole, &dev)))
        return NULL;
    hr = IMMDevice_Activate(dev, &iid_client, CLSCTX_INPROC_SERVER, NULL, (void **)&client);
    IMMDevice_Release(dev);
    if (FAILED(hr) || !client)
        return NULL;
    /* No dynamic objects: spatial sound is off for this device. */
    if (FAILED(ISpatialAudioClient_GetMaxDynamicObjectCount(client, &dynamic)) || !dynamic) {
        ISpatialAudioClient_Release(client);
        return NULL;
    }
    memset(&wf, 0, sizeof wf);
    wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    wf.nChannels = 1;
    wf.nSamplesPerSec = 48000;
    wf.wBitsPerSample = 32;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = 48000 * 4;
    for (int c = 0; c < CHANNELS; c++)
        mask |= (UINT32)speakers[c];
    memset(&params, 0, sizeof params);
    params.ObjectFormat = &wf;
    params.StaticObjectTypeMask = (AudioObjectType)mask;
    params.Category = AudioCategory_GameEffects;
    params.EventHandle = event;
    memset(&blob, 0, sizeof blob);
    blob.vt = VT_BLOB;
    blob.blob.cbSize = sizeof params;
    blob.blob.pBlobData = (BYTE *)&params;
    hr = ISpatialAudioClient_ActivateSpatialAudioStream(client, &blob, &iid_stream, (void **)&s);
    ISpatialAudioClient_Release(client);
    if (FAILED(hr)) {
        SDL_Log("audio: Windows refused the spatial output (0x%08lx)", (unsigned long)hr);
        return NULL;
    }
    return s;
}

/* Until told to stop, or the device goes or is no longer the default. */
static void play(IMMDeviceEnumerator *all, ISpatialAudioObjectRenderStream *s, ISpatialAudioObject **obj,
                 HANDLE event, LPCWSTR id)
{
    static float mix[LOONS_SPATIAL_BLOCK * CHANNELS];
    UINT32 left = 0;                    /* frames of the block yet to go out */
    Uint64 looked = SDL_GetTicks();

    while (!SDL_GetAtomicInt(&quit)) {
        UINT32 dynamic = 0, frames = 0;
        float *out[CHANNELS];
        bool good = true;

        if (SDL_GetTicks() - looked > 1000) {
            LPWSTR now = default_id(all);
            bool same = now && wcscmp(now, id) == 0;
            CoTaskMemFree(now);
            if (!same)
                return;
            looked = SDL_GetTicks();
        }
        if (WaitForSingleObject(event, 100) != WAIT_OBJECT_0)
            continue;
        if (FAILED(ISpatialAudioObjectRenderStream_BeginUpdatingAudioObjects(s, &dynamic, &frames)))
            return;
        for (int c = 0; c < CHANNELS; c++) {
            BYTE *bytes = NULL;
            UINT32 size = 0;
            if (FAILED(ISpatialAudioObject_GetBuffer(obj[c], &bytes, &size)) || !bytes || size / 4 < frames)
                good = false;
            out[c] = (float *)bytes;
        }
        for (UINT32 i = 0; good && i < frames; i++, left--) {
            const float *f;
            if (!left) {
                fill(mix, LOONS_SPATIAL_BLOCK);
                left = LOONS_SPATIAL_BLOCK;
            }
            f = &mix[(LOONS_SPATIAL_BLOCK - left) * CHANNELS];
            for (int c = 0; c < CHANNELS; c++)
                out[c][i] = f[c];
        }
        if (FAILED(ISpatialAudioObjectRenderStream_EndUpdatingAudioObjects(s)) || !good)
            return;
    }
}

static int SDLCALL spatial_main(void *unused)
{
    bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    HANDLE event = CreateEventW(NULL, FALSE, FALSE, NULL);
    IMMDeviceEnumerator *all = NULL;
    ISpatialAudioObjectRenderStream *s = NULL;
    ISpatialAudioObject *obj[CHANNELS] = { NULL };
    LPWSTR id = NULL;
    bool ok;

    (void)unused;
    ok = event && SUCCEEDED(CoCreateInstance(&clsid_devices, NULL, CLSCTX_ALL, &iid_devices, (void **)&all));
    CoTaskMemFree(tried);
    tried = all ? default_id(all) : NULL;
    ok = ok && (id = default_id(all)) != NULL && (s = open_stream(all, event)) != NULL;
    for (int c = 0; ok && c < CHANNELS; c++)
        ok = SUCCEEDED(ISpatialAudioObjectRenderStream_ActivateSpatialAudioObject(s, speakers[c], &obj[c]));
    ok = ok && SUCCEEDED(ISpatialAudioObjectRenderStream_Start(s));
    started = ok;
    SDL_SignalSemaphore(opened);
    if (ok) {
        SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_TIME_CRITICAL);
        play(all, s, obj, event, id);
        ISpatialAudioObjectRenderStream_Stop(s);
    }
    SDL_SetAtomicInt(&ended, 1);
    for (int c = 0; c < CHANNELS; c++)
        if (obj[c])
            ISpatialAudioObject_Release(obj[c]);
    if (s)
        ISpatialAudioObjectRenderStream_Release(s);
    CoTaskMemFree(id);
    if (all)
        IMMDeviceEnumerator_Release(all);
    if (event)
        CloseHandle(event);
    if (com)
        CoUninitialize();
    return 0;
}

bool loons_spatial_start(void (*f)(float *, int))
{
    fill = f;
    SDL_SetAtomicInt(&quit, 0);
    SDL_SetAtomicInt(&ended, 0);
    started = false;
    opened = SDL_CreateSemaphore(0);
    thread = SDL_CreateThread(spatial_main, "loons_spatial", NULL);
    if (thread)
        SDL_WaitSemaphore(opened);
    SDL_DestroySemaphore(opened);
    opened = NULL;
    if (!started)
        loons_spatial_stop();
    return started;
}

void loons_spatial_stop(void)
{
    SDL_SetAtomicInt(&quit, 1);
    if (thread)
        SDL_WaitThread(thread, NULL);
    thread = NULL;
}

bool loons_spatial_ended(void)
{
    return SDL_GetAtomicInt(&ended) != 0;
}

#else
typedef int loons_spatial_windows_only;
#endif
